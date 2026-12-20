#include "pch.h"
#include "Logging.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace Logging {

    namespace {

        constexpr size_t MessageStackBytes = 1024;          // one record; longer ones take the heap fallback
        constexpr size_t FlushThresholdBytes = 64 * 1024;   // wake the worker early once a buffer holds this much
        constexpr size_t MaxBufferBytes = 1024 * 1024;      // hard cap per buffer; past it records are dropped and counted
        constexpr size_t RetainedBytes = 128 * 1024;        // capacity kept across flushes; a burst's excess is given back
        constexpr auto FlushInterval = std::chrono::seconds( 1 );
        constexpr uint64_t StaleFlushMs = 3000;             // past this without a flush, producers write the queue themselves

        struct State {
            std::mutex QueueMutex;
            std::condition_variable Wake;

            std::vector<char> Buffers[2];
            int Active = 0;
            uint32_t Dropped = 0;
            bool Stopping = false;
            bool FlushRequested = false;

            std::mutex FileMutex; // serialises the file write: worker vs. producer fallback vs. Shutdown() drain

            std::atomic<bool> WorkerStarted = false;
            std::atomic<bool> FallbackReported = false;
            std::atomic<uint64_t> LastFlushTick = GetTickCount64();
        };

        /** Deliberately leaked: the worker is detached and must never touch a destroyed global
            during CRT teardown. */
        State& Get() {
            static State* state = [] {
                auto* s = new State();
                s->Buffers[0].reserve( RetainedBytes );
                s->Buffers[1].reserve( RetainedBytes );
                return s;
            }();
            return *state;
        }

        constexpr char LevelTag( Level level ) {
            switch ( level ) {
            case Level::Debug: return 'D';
            case Level::Warn:  return 'W';
            case Level::Error: return 'E';
            default:           return 'I';
            }
        }

        constexpr std::string_view FileName( const char* path ) {
            if ( !path ) return {};
            std::string_view v( path );
            if ( auto slash = v.find_last_of( "\\/" ); slash != std::string_view::npos ) v.remove_prefix( slash + 1 );
            return v;
        }

        /** Output iterator over a fixed buffer that drops - and remembers - anything past the end. */
        struct BoundedOutput {
            using difference_type = std::ptrdiff_t;

            char* Cursor = nullptr;
            char* End = nullptr;
            bool Overflowed = false;

            BoundedOutput& operator*() { return *this; }
            BoundedOutput& operator++() { return *this; }
            BoundedOutput& operator++( int ) { return *this; }
            BoundedOutput& operator=( char c ) {
                if ( Cursor < End ) *Cursor++ = c; else Overflowed = true;
                return *this;
            }
        };

        template<class Out>
        Out EmitRecord( Out out, Level level, const std::source_location& where,
            std::string_view fmt, std::format_args args ) {
            SYSTEMTIME t;
            GetLocalTime( &t );
            out = std::format_to( out, "[{:02}:{:02}:{:02}.{:03}] {} {:<5} | ",
                t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, LevelTag( level ), GetCurrentThreadId() );
            out = std::vformat_to( out, fmt, args );
            if ( level >= Level::Warn ) {
                out = std::format_to( out, "  ({}:{})", FileName( where.file_name() ), where.line() );
            }
            *out++ = '\n';
            return out;
        }

        void Enqueue( State& state, const char* data, size_t size ) {
            bool wake = false;
            {
                std::lock_guard lock( state.QueueMutex );
                auto& buffer = state.Buffers[state.Active];
                if ( buffer.size() + size > MaxBufferBytes ) {
                    ++state.Dropped;
                    return;
                }
                buffer.insert( buffer.end(), data, data + size );
                wake = buffer.size() >= FlushThresholdBytes;
            }
            if ( wake ) state.Wake.notify_one();
        }

        /** Hands the active buffer over to the flusher and starts producers on the other one.
            Returns nullptr when there is nothing to write. Caller holds QueueMutex. */
        std::vector<char>* RetireActive( State& state, uint32_t& outDropped ) {
            if ( state.Buffers[state.Active].empty() && state.Dropped == 0 ) return nullptr;
            std::vector<char>* retired = &state.Buffers[state.Active];
            state.Active ^= 1;
            outDropped = std::exchange( state.Dropped, 0u );
            return retired;
        }

        /** Caller holds FileMutex, which is what makes the retired buffer exclusively ours: producers
            only ever touch Buffers[Active], and the next swap needs FileMutex too. */
        void WriteRetired( State& state, std::vector<char>* retired, uint32_t dropped ) {
            if ( FILE* f = fopen( LogFilePath().c_str(), "a" ) ) {
                if ( dropped ) {
                    fprintf( f, "[logging] dropped %u message(s): in-memory queue full\n", dropped );
                }
                if ( !retired->empty() ) {
                    fwrite( retired->data(), 1, retired->size(), f );
                }
                fclose( f );
            }

            retired->clear();
            if ( retired->capacity() > RetainedBytes ) {
                retired->shrink_to_fit();
                retired->reserve( RetainedBytes );
            }
        }

        void FlushOnce( State& state ) {
            std::lock_guard fileLock( state.FileMutex );

            std::vector<char>* retired = nullptr;
            uint32_t dropped = 0;
            {
                std::lock_guard lock( state.QueueMutex );
                retired = RetireActive( state, dropped );
            }
            if ( retired ) WriteRetired( state, retired, dropped );
            state.LastFlushTick.store( GetTickCount64(), std::memory_order_relaxed );
        }

        /** Producer-side fallback so Log.txt still grows when the worker isn't flushing. Never blocks:
            if someone else is writing the file, the queue is being drained anyway. */
        void FlushIfStale( State& state ) {
            const uint64_t lastFlush = state.LastFlushTick.load( std::memory_order_relaxed );
            const uint64_t now = GetTickCount64();
            if ( now < lastFlush || (now - lastFlush) < StaleFlushMs ) return;

            std::unique_lock fileLock( state.FileMutex, std::try_to_lock );
            if ( !fileLock.owns_lock() ) return;

            if ( !state.FallbackReported.exchange( true ) ) {
                if ( FILE* f = fopen( LogFilePath().c_str(), "a" ) ) {
                    fprintf( f, "[logging] worker thread %s; thread %lu is flushing the queue itself\n",
                        state.WorkerStarted ? "stalled" : "never started", GetCurrentThreadId() );
                    fclose( f );
                }
            }

            std::vector<char>* retired = nullptr;
            uint32_t dropped = 0;
            {
                std::lock_guard lock( state.QueueMutex );
                retired = RetireActive( state, dropped );
            }
            if ( retired ) WriteRetired( state, retired, dropped );
            state.LastFlushTick.store( now, std::memory_order_relaxed );
        }

        void WorkerMain( State& state ) {
            state.WorkerStarted = true;
            for ( ;; ) {
                {
                    std::unique_lock lock( state.QueueMutex );
                    state.Wake.wait_for( lock, FlushInterval, [&state] {
                        return state.Stopping || state.FlushRequested
                            || state.Buffers[state.Active].size() >= FlushThresholdBytes;
                    } );
                    state.FlushRequested = false;
                    if ( state.Stopping ) return;
                }
                FlushOnce( state );
            }
        }

        /** Started from the first record. std::thread's constructor doesn't wait on the new thread,
            so this stays safe under the loader lock - the worker just idles until DllMain returns. */
        void EnsureWorker( State& state ) {
            static std::once_flag once;
            try {
                std::call_once( once, [&state] { std::thread( WorkerMain, std::ref( state ) ).detach(); } );
            } catch ( ... ) {
                // If the background thread cannot be created, producers write the queue themselves in FlushIfStale.
            }
        }

    } // namespace

    const std::string& LogFilePath() {
        static std::string path = [] {
            std::string p;
            p.resize( MAX_PATH );
            p.resize( GetModuleFileNameA( nullptr, p.data(), MAX_PATH ) );
            p.erase( p.find_last_of( '\\' ) + 1 );
            std::string dir = p + "Remaster";
            CreateDirectoryA( dir.c_str(), nullptr );
            p = dir + "\\Log.txt";
            return p;
        }();
        return path;
    }

    namespace Detail {
#if PUBLIC_RELEASE
        std::atomic<Level> MinLevel = Level::Info;
#else
        std::atomic<Level> MinLevel = Level::Debug;
#endif

        void Write( Level level, const std::source_location& where, std::string_view fmt, std::format_args args ) {
            try {
                char stack[MessageStackBytes];
                BoundedOutput out{ stack, stack + sizeof( stack ) };
                out = EmitRecord( out, level, where, fmt, args );

                State& state = Get();
                EnsureWorker( state );

                if ( !out.Overflowed ) {
                    Enqueue( state, stack, static_cast<size_t>( out.Cursor - stack ) );
                } else {
                    std::string big;
                    big.reserve( MessageStackBytes * 2 );
                    EmitRecord( std::back_inserter( big ), level, where, fmt, args );
                    Enqueue( state, big.data(), big.size() );
                }
                FlushIfStale( state );
            } catch ( ... ) {
                // Formatting or logging exceptions must never terminate or crash the game process
            }
        }

        void WriteBox( Level level, const std::source_location& where, std::string_view fmt, std::format_args args ) {
            Write( level, where, fmt, args );
            Flush();

            try {
                std::string message = std::vformat( fmt, args );
                const char* title = "GD3D11: Info!";
                UINT icon = MB_ICONASTERISK;
                if ( level == Level::Warn ) { title = "GD3D11: Warning!"; icon = MB_ICONEXCLAMATION; }
                else if ( level == Level::Error ) { title = "GD3D11: Error!"; icon = MB_ICONERROR; }
                MessageBoxA( nullptr, message.c_str(), title, MB_OK | icon | MB_TOPMOST );
            } catch ( ... ) {
            }
        }

        void WriteRecordDirect( Level level, const char* file, int line, const char* function, std::string_view message, uint32_t messageBoxStyle ) {
            if ( !IsEnabled( level ) && messageBoxStyle == 0 ) return;

            try {
                // Trim trailing newlines since EmitRecord / format adds it
                while ( !message.empty() && ( message.back() == '\n' || message.back() == '\r' ) ) {
                    message.remove_suffix( 1 );
                }

                if ( message.empty() && messageBoxStyle == 0 ) return;

                char stack[MessageStackBytes];
                BoundedOutput out{ stack, stack + sizeof( stack ) };

                SYSTEMTIME t;
                GetLocalTime( &t );
                out = std::format_to( out, "[{:02}:{:02}:{:02}.{:03}] {} {:<5} | {}",
                    t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, LevelTag( level ), GetCurrentThreadId(), message );
                if ( level >= Level::Warn && file && file[0] ) {
                    out = std::format_to( out, "  ({}:{})", FileName( file ), line );
                }
                *out++ = '\n';

                State& state = Get();
                EnsureWorker( state );

                if ( !out.Overflowed ) {
                    Enqueue( state, stack, static_cast<size_t>( out.Cursor - stack ) );
                } else {
                    std::string big;
                    big.reserve( message.size() + 128 );
                    std::format_to( std::back_inserter( big ), "[{:02}:{:02}:{:02}.{:03}] {} {:<5} | {}",
                        t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, LevelTag( level ), GetCurrentThreadId(), message );
                    if ( level >= Level::Warn && file && file[0] ) {
                        std::format_to( std::back_inserter( big ), "  ({}:{})", FileName( file ), line );
                    }
                    big += '\n';
                    Enqueue( state, big.data(), big.size() );
                }
                FlushIfStale( state );
            } catch ( ... ) {
                // Formatting or logging exceptions must never terminate or crash the game process
            }

            if ( messageBoxStyle > 0 ) {
                Flush();
                const char* title = "GD3D11: Info!";
                UINT icon = MB_ICONASTERISK;
                if ( level == Level::Warn ) { title = "GD3D11: Warning!"; icon = MB_ICONEXCLAMATION; }
                else if ( level == Level::Error ) { title = "GD3D11: Error!"; icon = MB_ICONERROR; }
                MessageBoxA( nullptr, std::string( message ).c_str(), title, MB_OK | icon | MB_TOPMOST );
            }
        }
    }

    void SetMinLevel( Level level ) noexcept {
        Detail::MinLevel.store( level, std::memory_order_relaxed );
    }

    void ClearFile() {
        std::lock_guard fileLock( Get().FileMutex );
        if ( FILE* f = fopen( LogFilePath().c_str(), "w" ) ) fclose( f );
    }

    void Flush() {
        State& state = Get();
        {
            std::lock_guard lock( state.QueueMutex );
            state.FlushRequested = true;
        }
        state.Wake.notify_one();
    }

    void FlushSync() {
        FlushOnce( Get() );
    }

    void Shutdown() {
        State& state = Get();

        std::unique_lock fileLock( state.FileMutex, std::try_to_lock );
        std::unique_lock lock( state.QueueMutex, std::try_to_lock );
        if ( !lock.owns_lock() ) return;

        state.Stopping = true;
        std::vector<char>* retired = nullptr;
        uint32_t dropped = 0;
        if ( fileLock.owns_lock() ) retired = RetireActive( state, dropped );
        lock.unlock();

        state.Wake.notify_all();
        if ( retired ) WriteRetired( state, retired, dropped );
    }

} // namespace Logging
