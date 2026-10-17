#pragma once
#include <iostream>
#include <Windows.h>
#include <sstream>
#include <vector>
#include <string>
#include "Toolbox.h"
#include <mutex>
#include "Logging.h"

#define USE_LOG

inline const std::string& GetLogFilePath() {
    return Logging::LogFilePath();
}
__declspec(selectany) std::string LOGFILE;

#define XLE(x) { XRESULT xr = (x); if (xr != XRESULT::XR_SUCCESS){ LogError() << #x << " failed with code: " << std::hex << xr << " (" + Toolbox::MakeErrorString(xr) + ")";}}

#define LE(x) { hr = (x); if (FAILED(hr)){LogError() << "failed with code: " << std::hex << hr << "!"; } }
#define LE_R(x) { hr = (x); if (FAILED(hr)){LogError() << "failed with code: " << std::hex << hr << "!"; return hr;} }
#define LE_RV(x) { hr = (x); if (FAILED(hr)){LogError() << "failed with code: " << std::hex << hr << "!"; return;} }
#define LE_RB(x) { hr = (x); if (FAILED(hr)){LogError() << "failed with code: " << std::hex << hr << "!"; return false;} }

#define ErrorBox(Msg) MessageBoxA(nullptr,Msg,"GD3D11: Error!",MB_OK|MB_ICONERROR|MB_TOPMOST)
#define InfoBox(Msg) MessageBoxA(nullptr,Msg,"GD3D11: Info!",MB_OK|MB_ICONASTERISK|MB_TOPMOST)
#define WarnBox(Msg) MessageBoxA(nullptr,Msg,"GD3D11: Warning!",MB_OK|MB_ICONEXCLAMATION|MB_TOPMOST)

#ifndef __FUNCSIG__
#define __FUNCSIG__ __builtin_FUNCSIG()
#endif

#define LogInfo() Log(Logging::Level::Info, __FILE__, __LINE__, __FUNCSIG__)
#define LogWarn() Log(Logging::Level::Warn, __FILE__, __LINE__, __FUNCSIG__, true)
#define LogError() Log(Logging::Level::Error, __FILE__, __LINE__, __FUNCSIG__, true)

#define LogInfoBox() Log(Logging::Level::Info, __FILE__, __LINE__, __FUNCSIG__, false, 1)
#define LogWarnBox() Log(Logging::Level::Warn, __FILE__, __LINE__, __FUNCSIG__, true, 2)
#define LogErrorBox() Log(Logging::Level::Error, __FILE__, __LINE__, __FUNCSIG__, true, 3)

class Log {
public:
    Log( Logging::Level level, const char* file, int line, const char* function, bool bIncludeInfo = false, UINT messageBox = 0 )
        : m_Level( level ), m_File( file ), m_Line( line ), m_Function( function ), m_IncludeInfo( bIncludeInfo ), m_MessageBoxStyle( messageBox )
    {
    }

    Log( const char* type, const char* file, int line, const char* function, bool bIncludeInfo = false, UINT messageBox = 0 )
        : m_File( file ), m_Line( line ), m_Function( function ), m_IncludeInfo( bIncludeInfo ), m_MessageBoxStyle( messageBox )
    {
        if ( type && ( type[0] == 'E' || type[0] == 'e' ) ) m_Level = Logging::Level::Error;
        else if ( type && ( type[0] == 'W' || type[0] == 'w' ) ) m_Level = Logging::Level::Warn;
        else if ( type && ( type[0] == 'D' || type[0] == 'd' ) ) m_Level = Logging::Level::Debug;
        else m_Level = Logging::Level::Info;
    }

    ~Log() {
        Flush();
    }

    static void Clear() {
        Logging::ClearFile();
    }

#pragma warning( push )
#pragma warning( disable : 6392 )

    template< typename T >
    inline Log& operator << ( const T& obj ) {
        Message << obj;
        return *this;
    }

    template< typename T >
    inline Log& operator << ( const T* obj ) {
        Message << obj;
        return *this;
    }

    template<>
    inline Log& operator << ( const wchar_t* wide ) {
        if ( !wide ) {
            Message << "(null)";
            return *this;
        }
        char utf8Str[1024];
        int len = WideCharToMultiByte( CP_UTF8, 0, wide, -1, utf8Str, sizeof( utf8Str ), nullptr, nullptr );
        if ( len > 1 ) {
            Message << std::string_view( utf8Str, static_cast<size_t>( len - 1 ) );
        } else if ( len <= 0 ) {
            int required = WideCharToMultiByte( CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr );
            if ( required > 1 ) {
                std::string heapStr( static_cast<size_t>( required - 1 ), '\0' );
                WideCharToMultiByte( CP_UTF8, 0, wide, -1, heapStr.data(), required, nullptr, nullptr );
                Message << heapStr;
            }
        }
        return *this;
    }

    inline Log& operator << ( std::ostream& (*fn)(std::ostream&) ) {
        Message << fn;
        return *this;
    }

    inline Log& operator << ( std::ios_base& (*fn)(std::ios_base&) ) {
        Message << fn;
        return *this;
    }

#pragma warning( pop )

    inline void Flush() {
        std::string str = Message.str();
        Logging::Detail::WriteRecordDirect( m_Level, m_File, m_Line, m_Function, str, m_MessageBoxStyle );
    }

private:
    Logging::Level m_Level = Logging::Level::Info;
    const char* m_File = nullptr;
    int m_Line = 0;
    const char* m_Function = nullptr;
    bool m_IncludeInfo = false;
    UINT m_MessageBoxStyle = 0;
    std::stringstream Message;
};
