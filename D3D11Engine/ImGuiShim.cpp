#include "ImGuiShim.h"
#include "GSky.h"
#include "D3D11PfxRenderer.h"
#include "D3D11PFX_FSR3.h"
#include "D3D11PipelineStateCache.h"
#include <windowsx.h>

#include "zCParser.h"
#include "zCOption.h"
#include <map>
#include <vector>
#include <algorithm>
#include <array>
#include <chrono>
#include <numeric>
#include <codecvt>
#include <cstdio>
#include <cmath>

namespace ImGui {
    void TextUnformatted( const wchar_t* text ) {
        char dest[64];
        auto len = WideCharToMultiByte(CP_UTF8, 0, text, -1, dest, sizeof(dest), NULL, NULL);
        dest[std::min(static_cast<size_t>(len), sizeof(dest) - 1)] = '\0';
        ImGui::TextUnformatted( dest );
    }
}

#if defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
extern bool haveWindAnimations;
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam );
extern float* ShadowMapLambda;
extern float* ShadowMapBias;

enum class TX_QUALITY : uint16_t {
    VeryLow = 128,
    Low = 256,
    Medium = 512,
    High = 1024,
    VeryHigh = 2048,
    MAX = 16384,
};

namespace {
    bool GetSettingsUiGeometry( HWND window, float& clientWidth, float& clientHeight, float& uiScale, POINT* cursorPos = nullptr )
    {
        RECT clientRect = {};
        if ( !window || !Engine::GraphicsEngine || !Engine::GAPI
            || !GetClientRect( window, &clientRect ) ) {
            return false;
        }

        clientWidth = static_cast<float>( std::max<LONG>( 1, clientRect.right - clientRect.left ) );
        clientHeight = static_cast<float>( std::max<LONG>( 1, clientRect.bottom - clientRect.top ) );

        float contentOffsetX = 0.0f;
        float contentOffsetY = 0.0f;
        const INT2 backbuffer = Engine::GraphicsEngine->GetBackbufferResolution();
        const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
        if ( settings.StretchWindow && backbuffer.x > 0 && backbuffer.y > 0 ) {
            const float renderAspect = static_cast<float>( backbuffer.x ) / static_cast<float>( backbuffer.y );
            const float clientAspect = clientWidth / clientHeight;
            if ( std::abs( renderAspect - clientAspect ) > 0.001f ) {
                if ( clientAspect > renderAspect ) {
                    const float fittedWidth = clientHeight * renderAspect;
                    contentOffsetX = ( clientWidth - fittedWidth ) * 0.5f;
                    clientWidth = fittedWidth;
                } else {
                    const float fittedHeight = clientWidth / renderAspect;
                    contentOffsetY = ( clientHeight - fittedHeight ) * 0.5f;
                    clientHeight = fittedHeight;
                }
            }
        }
        // Keep the settings UI at a stable physical size matching the 1080p design baseline,
        // scaled by a 1.25x comfort factor for optimal readability across all resolutions.
        // clientWidth and clientHeight already represent physical render pixels, which inherently
        // scales for 4K / High-DPI displays without multiplying by Windows desktop DPI scale.
        constexpr float f11BaseScale = 1.25f;
        uiScale = std::max( 0.01f,
            std::min( clientWidth / 1920.0f, clientHeight / 1080.0f ) * f11BaseScale );

        if ( cursorPos ) {
            if ( !GetCursorPos( cursorPos ) || !ScreenToClient( window, cursorPos ) ) {
                return false;
            }
            cursorPos->x -= static_cast<LONG>( std::lround( contentOffsetX ) );
            cursorPos->y -= static_cast<LONG>( std::lround( contentOffsetY ) );
        }
        return true;
    }

    bool IsMouseActionMessage( UINT msg )
    {
        switch ( msg ) {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_RBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MBUTTONDBLCLK:
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
            case WM_XBUTTONDBLCLK:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
                return true;
            default:
                return false;
        }
    }

    void ApplyGD3D11DarkStyle()
    {
        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowRounding = 10.0f;
        style.ChildRounding = 7.0f;
        style.FrameRounding = 6.0f;
        style.PopupRounding = 8.0f;
        style.ScrollbarRounding = 6.0f;
        style.GrabRounding = 6.0f;
        style.FrameBorderSize = 1.0f;
        style.WindowBorderSize = 1.0f;
        style.PopupBorderSize = 1.0f;

        ImVec4* colors = style.Colors;
        colors[ImGuiCol_Text] = ImVec4( 0.92f, 0.94f, 0.97f, 1.00f );
        colors[ImGuiCol_TextDisabled] = ImVec4( 0.48f, 0.52f, 0.58f, 1.00f );
        colors[ImGuiCol_WindowBg] = ImVec4( 0.048f, 0.056f, 0.074f, 0.98f );
        colors[ImGuiCol_ChildBg] = ImVec4( 0.072f, 0.084f, 0.110f, 0.65f );
        colors[ImGuiCol_PopupBg] = ImVec4( 0.055f, 0.064f, 0.086f, 0.98f );
        // Keep alternating section rows subtle so controls and switches stand out cleanly.
        colors[ImGuiCol_TableRowBg] = ImVec4( 0.068f, 0.078f, 0.100f, 0.55f );
        colors[ImGuiCol_TableRowBgAlt] = ImVec4( 0.086f, 0.098f, 0.124f, 0.55f );
        colors[ImGuiCol_Border] = ImVec4( 0.56f, 0.65f, 0.78f, 0.16f );
        colors[ImGuiCol_BorderShadow] = ImVec4( 0.00f, 0.00f, 0.00f, 0.00f );
        colors[ImGuiCol_FrameBg] = ImVec4( 0.115f, 0.135f, 0.174f, 0.86f );
        colors[ImGuiCol_FrameBgHovered] = ImVec4( 0.155f, 0.184f, 0.238f, 0.96f );
        colors[ImGuiCol_FrameBgActive] = ImVec4( 0.190f, 0.228f, 0.295f, 1.00f );
        colors[ImGuiCol_TitleBg] = ImVec4( 0.070f, 0.082f, 0.106f, 1.00f );
        colors[ImGuiCol_TitleBgActive] = ImVec4( 0.100f, 0.118f, 0.152f, 1.00f );
        colors[ImGuiCol_TitleBgCollapsed] = ImVec4( 0.048f, 0.056f, 0.074f, 0.90f );
        colors[ImGuiCol_MenuBarBg] = ImVec4( 0.085f, 0.098f, 0.125f, 1.00f );
        colors[ImGuiCol_ScrollbarBg] = ImVec4( 0.045f, 0.052f, 0.068f, 0.80f );
        colors[ImGuiCol_ScrollbarGrab] = ImVec4( 0.28f, 0.32f, 0.39f, 1.00f );
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4( 0.36f, 0.42f, 0.51f, 1.00f );
        colors[ImGuiCol_ScrollbarGrabActive] = ImVec4( 0.46f, 0.54f, 0.66f, 1.00f );
        colors[ImGuiCol_CheckMark] = ImVec4( 0.42f, 0.70f, 0.98f, 1.00f );
        colors[ImGuiCol_SliderGrab] = ImVec4( 0.34f, 0.60f, 0.88f, 1.00f );
        colors[ImGuiCol_SliderGrabActive] = ImVec4( 0.48f, 0.76f, 1.00f, 1.00f );
        colors[ImGuiCol_Button] = ImVec4( 0.125f, 0.146f, 0.188f, 0.90f );
        colors[ImGuiCol_ButtonHovered] = ImVec4( 0.175f, 0.208f, 0.268f, 1.00f );
        colors[ImGuiCol_ButtonActive] = ImVec4( 0.215f, 0.256f, 0.330f, 1.00f );
        colors[ImGuiCol_Header] = ImVec4( 0.145f, 0.172f, 0.222f, 0.92f );
        colors[ImGuiCol_HeaderHovered] = ImVec4( 0.200f, 0.242f, 0.315f, 1.00f );
        colors[ImGuiCol_HeaderActive] = ImVec4( 0.245f, 0.300f, 0.390f, 1.00f );
        colors[ImGuiCol_Separator] = ImVec4( 0.56f, 0.65f, 0.78f, 0.14f );
        colors[ImGuiCol_SeparatorHovered] = ImVec4( 0.42f, 0.68f, 0.95f, 0.85f );
        colors[ImGuiCol_SeparatorActive] = ImVec4( 0.55f, 0.80f, 1.00f, 1.00f );
        colors[ImGuiCol_ResizeGrip] = ImVec4( 0.38f, 0.62f, 0.88f, 0.40f );
        colors[ImGuiCol_ResizeGripHovered] = ImVec4( 0.48f, 0.74f, 1.00f, 0.75f );
        colors[ImGuiCol_ResizeGripActive] = ImVec4( 0.58f, 0.82f, 1.00f, 1.00f );
        colors[ImGuiCol_Tab] = ImVec4( 0.105f, 0.122f, 0.158f, 1.00f );
        colors[ImGuiCol_TabHovered] = ImVec4( 0.185f, 0.220f, 0.285f, 1.00f );
        colors[ImGuiCol_TabActive] = ImVec4( 0.145f, 0.172f, 0.224f, 1.00f );
        colors[ImGuiCol_TabUnfocused] = ImVec4( 0.075f, 0.088f, 0.114f, 1.00f );
        colors[ImGuiCol_TabUnfocusedActive] = ImVec4( 0.115f, 0.136f, 0.176f, 1.00f );
        colors[ImGuiCol_TextSelectedBg] = ImVec4( 0.34f, 0.60f, 0.88f, 0.35f );
        colors[ImGuiCol_NavHighlight] = ImVec4( 0.46f, 0.74f, 1.00f, 0.75f );
        colors[ImGuiCol_NavWindowingHighlight] = ImVec4( 0.92f, 0.94f, 0.97f, 0.70f );
        colors[ImGuiCol_NavWindowingDimBg] = ImVec4( 0.00f, 0.00f, 0.00f, 0.45f );
        colors[ImGuiCol_ModalWindowDimBg] = ImVec4( 0.00f, 0.00f, 0.00f, 0.55f );
    }

    ImVec4 LerpImVec4( const ImVec4& a, const ImVec4& b, float t )
    {
        return ImVec4(
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t,
            a.w + (b.w - a.w) * t );
    }

    float GetMenuToggleWidth()
    {
        return std::round( ImGui::GetFrameHeight() * 1.40f );
    }

    void DrawSectionCard( ImDrawList* drawList, const ImVec2& minPt, const ImVec2& maxPt )
    {
        const float pad = 4.0f;
        const ImVec2 cardMin( minPt.x - pad, minPt.y - pad );
        const ImVec2 cardMax( maxPt.x + pad, maxPt.y + pad );
        drawList->AddRectFilled( cardMin, cardMax, ImGui::GetColorU32( ImVec4( 1.0f, 1.0f, 1.0f, 0.032f ) ), 7.0f );
        drawList->AddRect( cardMin, cardMax, ImGui::GetColorU32( ImVec4( 0.56f, 0.65f, 0.78f, 0.12f ) ), 7.0f, 0, 1.0f );
    }
    int FindNearestStepIndex( float value, const float* levels, int levelCount )
    {
        int bestIndex = 0;
        float bestDistance = fabsf( value - levels[0] );
        for ( int i = 1; i < levelCount; ++i ) {
            const float distance = fabsf( value - levels[i] );
            if ( distance < bestDistance ) {
                bestIndex = i;
                bestDistance = distance;
            }
        }
        return bestIndex;
    }

    void ComputeModernSliderLayout( const char* displayText, float& outTrackW, float& outPillW, float& outPillGap )
    {
        const float totalWidth = ImGui::CalcItemWidth();
        const bool hasText = displayText && displayText[0] != '\0';
        outPillW = hasText ? std::min( totalWidth * 0.65f, 56.0f ) : 0.0f;
        outPillGap = hasText ? 6.0f : 0.0f;
        outTrackW = std::max( 1.0f, totalWidth - outPillW - outPillGap );
    }

    void DrawModernSliderVisual(
        ImDrawList* drawList,
        const ImVec2& trackMin,
        const ImVec2& trackMax,
        float pillWidth,
        float pillGap,
        float normValue,
        bool active,
        bool hovered,
        bool muted,
        bool drawTicks,
        int maxTickIndex,
        int emphasizedTick,
        const char* displayText )
    {
        const float height = trackMax.y - trackMin.y;
        const bool hasText = displayText && displayText[0] != '\0' && pillWidth > 0.0f;
        const float knobRadius = std::clamp( height * 0.27f, 5.0f, 6.5f );
        // Match ImGui's internal SliderBehavior grab center (FramePadding.x + GrabMinSize * 0.5f with GrabMinSize=12).
        const float grabEdgePad = ImGui::GetStyle().FramePadding.x + 6.0f;
        const float firstX = trackMin.x + grabEdgePad;
        const float lastX = std::max( firstX, trackMax.x - grabEdgePad );
        const float usableWidth = std::max( 0.0f, lastX - firstX );
        const float centerY = (trackMin.y + trackMax.y) * 0.5f;
        const float trackHalfH = 2.0f;
        const float clampedNorm = std::clamp( normValue, 0.0f, 1.0f );
        const float knobX = firstX + usableWidth * clampedNorm;

        // Subtle track background
        const ImU32 trackBg = ImGui::GetColorU32(
            muted ? ImVec4( 0.16f, 0.18f, 0.22f, 0.45f )
                  : (hovered || active ? ImVec4( 0.24f, 0.28f, 0.36f, 0.90f ) : ImVec4( 0.18f, 0.21f, 0.27f, 0.80f )) );
        drawList->AddRectFilled(
            ImVec2( firstX - 2.0f, centerY - trackHalfH ),
            ImVec2( lastX + 2.0f, centerY + trackHalfH ),
            trackBg, trackHalfH );

        // Filled progress bar up to knob
        if ( clampedNorm > 0.001f ) {
            const ImU32 fillCol = ImGui::GetColorU32(
                muted ? ImVec4( 0.30f, 0.36f, 0.45f, 0.45f )
                      : (active ? ImVec4( 0.44f, 0.72f, 1.00f, 1.00f ) : ImVec4( 0.32f, 0.58f, 0.88f, 0.95f )) );
            drawList->AddRectFilled(
                ImVec2( firstX - 2.0f, centerY - trackHalfH ),
                ImVec2( knobX, centerY + trackHalfH ),
                fillCol, trackHalfH );
        }

        if ( drawTicks && maxTickIndex > 0 ) {
            const ImU32 minorTick = ImGui::GetColorU32( ImGuiCol_TextDisabled, muted ? 0.22f : 0.50f );
            const ImU32 empColor = muted
                ? ImGui::GetColorU32( ImGuiCol_TextDisabled, 0.32f )
                : ImGui::GetColorU32( ImVec4( 0.56f, 0.78f, 1.00f, 0.85f ) );
            for ( int tick = 0; tick <= maxTickIndex; ++tick ) {
                const float x = firstX + usableWidth * (static_cast<float>(tick) / maxTickIndex);
                if ( tick == emphasizedTick ) {
                    drawList->AddLine( ImVec2( x, centerY - 5.0f ), ImVec2( x, centerY + 5.0f ), empColor, 1.5f );
                } else {
                    drawList->AddLine( ImVec2( x, centerY - 2.5f ), ImVec2( x, centerY + 2.5f ), minorTick, 1.0f );
                }
            }
        }

        // Circular knob with accent ring
        const float drawRadius = (hovered || active) ? knobRadius + 0.8f : knobRadius;
        const ImU32 ringCol = ImGui::GetColorU32(
            muted ? ImVec4( 0.36f, 0.40f, 0.48f, 0.75f )
                  : (active ? ImVec4( 0.48f, 0.76f, 1.00f, 1.00f ) : ImVec4( 0.36f, 0.64f, 0.94f, 1.00f )) );
        const ImU32 coreCol = ImGui::GetColorU32(
            muted ? ImVec4( 0.65f, 0.68f, 0.74f, 0.85f ) : ImVec4( 0.96f, 0.98f, 1.00f, 1.00f ) );
        drawList->AddCircleFilled( ImVec2( knobX, centerY + 1.0f ), drawRadius + 0.5f, ImGui::GetColorU32( ImVec4( 0, 0, 0, 0.35f ) ), 16 );
        drawList->AddCircleFilled( ImVec2( knobX, centerY ), drawRadius, ringCol, 16 );
        drawList->AddCircleFilled( ImVec2( knobX, centerY ), std::max( 2.0f, drawRadius - 2.0f ), coreCol, 16 );

        if ( hasText ) {
            const ImVec2 pillMin( trackMax.x + pillGap, trackMin.y + 1.0f );
            const ImVec2 pillMax( trackMax.x + pillGap + pillWidth, trackMax.y - 1.0f );
            drawList->AddRectFilled( pillMin, pillMax, ImGui::GetColorU32( ImVec4( 1.0f, 1.0f, 1.0f, 0.06f ) ), 4.0f );
            const ImVec2 textSize = ImGui::CalcTextSize( displayText );
            drawList->AddText(
                ImVec2( pillMin.x + (pillWidth - textSize.x) * 0.5f,
                    trackMin.y + (height - textSize.y) * 0.5f ),
                ImGui::GetColorU32( muted ? ImGuiCol_TextDisabled : ImGuiCol_Text ), displayText );
        }
    }

    bool ModernSliderInt(
        const char* label,
        int* v,
        int v_min,
        int v_max,
        const char* format,
        ImGuiSliderFlags flags = 0,
        bool muted = false,
        const char* overrideText = nullptr )
    {
        char textBuf[64] = {};
        if ( overrideText && overrideText[0] != '\0' ) {
            std::snprintf( textBuf, sizeof( textBuf ), "%s", overrideText );
        } else {
            std::snprintf( textBuf, sizeof( textBuf ), format ? format : "%d", *v );
        }
        float trackW = 0.0f, pillW = 0.0f, pillGap = 0.0f;
        ComputeModernSliderLayout( textBuf, trackW, pillW, pillGap );

        ImGui::BeginGroup();
        ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrab, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrabActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_GrabMinSize, 12.0f );
        ImGui::SetNextItemWidth( trackW );
        const bool changed = ImGui::SliderInt( label, v, v_min, v_max, "", flags );
        ImGui::PopStyleVar( 2 );
        ImGui::PopStyleColor( 5 );

        const ImVec2 trackMin = ImGui::GetItemRectMin();
        const ImVec2 trackMax = ImGui::GetItemRectMax();
        const bool active = ImGui::IsItemActive();
        const bool hovered = ImGui::IsItemHovered();
        if ( pillW > 0.0f && trackMax.y > trackMin.y ) {
            ImGui::SameLine( 0.0f, pillGap );
            ImGui::Dummy( ImVec2( pillW, trackMax.y - trackMin.y ) );
        }
        ImGui::EndGroup();

        if ( trackMax.x <= trackMin.x || trackMax.y <= trackMin.y || v_max <= v_min ) {
            return changed;
        }
        if ( !overrideText || overrideText[0] == '\0' ) {
            std::snprintf( textBuf, sizeof( textBuf ), format ? format : "%d", *v );
        }
        const float norm = static_cast<float>(*v - v_min) / static_cast<float>(v_max - v_min);
        DrawModernSliderVisual(
            ImGui::GetWindowDrawList(), trackMin, trackMax, pillW, pillGap, norm,
            active, hovered, muted, false, 0, -1, textBuf );
        return changed;
    }

    bool ModernSliderFloat(
        const char* label,
        float* v,
        float v_min,
        float v_max,
        const char* format,
        ImGuiSliderFlags flags = 0 )
    {
        char textBuf[64] = {};
        std::snprintf( textBuf, sizeof( textBuf ), format ? format : "%.2f", *v );
        float trackW = 0.0f, pillW = 0.0f, pillGap = 0.0f;
        ComputeModernSliderLayout( textBuf, trackW, pillW, pillGap );

        ImGui::BeginGroup();
        ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrab, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrabActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_GrabMinSize, 12.0f );
        ImGui::SetNextItemWidth( trackW );
        const bool changed = ImGui::SliderFloat( label, v, v_min, v_max, "", flags );
        ImGui::PopStyleVar( 2 );
        ImGui::PopStyleColor( 5 );

        const ImVec2 trackMin = ImGui::GetItemRectMin();
        const ImVec2 trackMax = ImGui::GetItemRectMax();
        const bool active = ImGui::IsItemActive();
        const bool hovered = ImGui::IsItemHovered();
        if ( pillW > 0.0f && trackMax.y > trackMin.y ) {
            ImGui::SameLine( 0.0f, pillGap );
            ImGui::Dummy( ImVec2( pillW, trackMax.y - trackMin.y ) );
        }
        ImGui::EndGroup();

        if ( trackMax.x <= trackMin.x || trackMax.y <= trackMin.y || v_max <= v_min ) {
            return changed;
        }
        std::snprintf( textBuf, sizeof( textBuf ), format ? format : "%.2f", *v );
        const float norm = (*v - v_min) / (v_max - v_min);
        DrawModernSliderVisual(
            ImGui::GetWindowDrawList(), trackMin, trackMax, pillW, pillGap, norm,
            active, hovered, false, false, 0, -1, textBuf );
        return changed;
    }

    bool SliderSteppedIndex(
        const char* label,
        int* index,
        int maximumIndex,
        bool drawTicks,
        int emphasizedTick = -1,
        const char* displayText = nullptr,
        bool mutedTicks = false )
    {
        *index = std::clamp( *index, 0, maximumIndex );
        float trackW = 0.0f, pillW = 0.0f, pillGap = 0.0f;
        ComputeModernSliderLayout( displayText, trackW, pillW, pillGap );

        // Let ImGui handle mouse, keyboard and gamepad interaction with an integer
        // slider sized to the exact visual track width (excluding the right-hand value pill).
        ImGui::BeginGroup();
        ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_FrameBgActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrab, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleColor( ImGuiCol_SliderGrabActive, ImVec4( 0, 0, 0, 0 ) );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_GrabMinSize, 12.0f );
        ImGui::SetNextItemWidth( trackW );
        const bool changed = ImGui::SliderInt(
            label, index, 0, maximumIndex, "", ImGuiSliderFlags_AlwaysClamp );
        ImGui::PopStyleVar( 2 );
        ImGui::PopStyleColor( 5 );

        const ImVec2 trackMin = ImGui::GetItemRectMin();
        const ImVec2 trackMax = ImGui::GetItemRectMax();
        const bool active = ImGui::IsItemActive();
        const bool hovered = ImGui::IsItemHovered();
        if ( pillW > 0.0f && trackMax.y > trackMin.y ) {
            ImGui::SameLine( 0.0f, pillGap );
            ImGui::Dummy( ImVec2( pillW, trackMax.y - trackMin.y ) );
        }
        ImGui::EndGroup();

        if ( trackMax.x <= trackMin.x || trackMax.y <= trackMin.y || maximumIndex <= 0 ) {
            return changed;
        }

        const float norm = static_cast<float>(*index) / static_cast<float>(maximumIndex);
        DrawModernSliderVisual(
            ImGui::GetWindowDrawList(), trackMin, trackMax, pillW, pillGap, norm,
            active, hovered, mutedTicks, drawTicks, maximumIndex, emphasizedTick, displayText );

        return changed;
    }

    bool SliderNormalizedUiStrength(
        const char* label, float* value, bool mutedTicks = false, const char* displayText = nullptr )
    {
        const std::array<float, 11> levels = {
            0.0f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f,
            1.2f, 1.4f, 1.6f, 1.8f, 2.0f
        };
        int index = FindNearestStepIndex( *value, levels.data(), static_cast<int>(levels.size()) );
        *value = levels[index];
        if ( SliderSteppedIndex( label, &index, 10, true, 5, displayText, mutedTicks ) ) {
            *value = levels[index];
            return true;
        }
        return false;
    }

    struct StrengthControlMemory {
        float RestoreValue = 0.0f;
        bool RestoreOnEnable = false;
    };

    std::map<std::string, StrengthControlMemory> StrengthControlMemories;

    bool MenuCheckbox( const char* label, bool* value )
    {
        const float frameH = ImGui::GetFrameHeight();
        const float toggleW = GetMenuToggleWidth();
        const char* labelEnd = label;
        while ( *labelEnd != '\0' && !(labelEnd[0] == '#' && labelEnd[1] == '#') ) {
            ++labelEnd;
        }
        const bool hasText = (labelEnd > label);
        const ImVec2 textSize = hasText ? ImGui::CalcTextSize( label, labelEnd ) : ImVec2( 0.0f, 0.0f );
        const float totalW = hasText
            ? (toggleW + ImGui::GetStyle().ItemInnerSpacing.x + textSize.x)
            : toggleW;

        const bool pressed = ImGui::InvisibleButton( label, ImVec2( totalW, frameH ) );
        if ( pressed ) {
            *value = !*value;
        }

        const ImGuiID id = ImGui::GetItemID();
        static std::map<ImGuiID, float> s_toggleAnim;
        auto [it, inserted] = s_toggleAnim.emplace( id, *value ? 1.0f : 0.0f );
        const float target = *value ? 1.0f : 0.0f;
        if ( !inserted ) {
            const float dt = std::clamp( ImGui::GetIO().DeltaTime, 0.0f, 0.05f );
            it->second += (target - it->second) * (1.0f - std::exp( -18.0f * dt ));
            if ( fabsf( target - it->second ) < 0.002f ) {
                it->second = target;
            }
        }
        const float anim = std::clamp( it->second, 0.0f, 1.0f );

        const ImVec2 itemMin = ImGui::GetItemRectMin();
        const float trackH = std::max( 12.0f, std::round( frameH * 0.78f ) );
        const float trackY = itemMin.y + (frameH - trackH) * 0.5f;
        const ImVec2 trackMin( itemMin.x, trackY );
        const ImVec2 trackMax( itemMin.x + toggleW, trackY + trackH );
        const float rounding = trackH * 0.5f;
        const bool hovered = ImGui::IsItemHovered();

        const ImVec4 offTrack = hovered ? ImVec4( 0.22f, 0.25f, 0.32f, 0.96f ) : ImVec4( 0.16f, 0.19f, 0.24f, 0.92f );
        const ImVec4 onTrack  = hovered ? ImVec4( 0.38f, 0.66f, 0.96f, 1.00f ) : ImVec4( 0.29f, 0.55f, 0.86f, 0.98f );
        const ImVec4 offBorder = ImVec4( 0.56f, 0.65f, 0.78f, hovered ? 0.36f : 0.22f );
        const ImVec4 onBorder  = ImVec4( 0.64f, 0.84f, 1.00f, hovered ? 0.70f : 0.50f );

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled( trackMin, trackMax, ImGui::GetColorU32( LerpImVec4( offTrack, onTrack, anim ) ), rounding );
        drawList->AddRect( trackMin, trackMax, ImGui::GetColorU32( LerpImVec4( offBorder, onBorder, anim ) ), rounding, 0, 1.0f );

        const float knobPad = 2.0f;
        const float knobRadius = trackH * 0.5f - knobPad;
        const float knobXStart = trackMin.x + knobPad + knobRadius;
        const float knobXEnd   = trackMax.x - knobPad - knobRadius;
        const float knobX = knobXStart + (knobXEnd - knobXStart) * anim;
        const float knobY = (trackMin.y + trackMax.y) * 0.5f;
        const ImVec4 knobCol = LerpImVec4( ImVec4( 0.78f, 0.82f, 0.88f, 1.0f ), ImVec4( 1.0f, 1.0f, 1.0f, 1.0f ), anim );
        drawList->AddCircleFilled( ImVec2( knobX, knobY + 0.8f ), knobRadius, ImGui::GetColorU32( ImVec4( 0, 0, 0, 0.30f ) ), 16 );
        drawList->AddCircleFilled( ImVec2( knobX, knobY ), knobRadius, ImGui::GetColorU32( knobCol ), 16 );

        if ( hasText ) {
            const float textX = trackMax.x + ImGui::GetStyle().ItemInnerSpacing.x;
            const float textY = itemMin.y + (frameH - textSize.y) * 0.5f;
            drawList->AddText( ImVec2( textX, textY ), ImGui::GetColorU32( ImGuiCol_Text ), label, labelEnd );
        }
        return pressed;
    }

    void ResetStrengthControlMemories()
    {
        StrengthControlMemories.clear();
    }

    bool CoupledStrengthCheckbox(
        const char* checkboxLabel, const char* stateKey, bool* enabled,
        float* normalizedValue, float defaultValue )
    {
        if ( !MenuCheckbox( checkboxLabel, enabled ) ) {
            return false;
        }

        StrengthControlMemory& memory = StrengthControlMemories[stateKey];
        if ( !*enabled ) {
            if ( *normalizedValue > 0.0f ) {
                memory.RestoreValue = *normalizedValue;
                memory.RestoreOnEnable = true;
            }
            *normalizedValue = 0.0f;
        } else {
            *normalizedValue = memory.RestoreOnEnable ? memory.RestoreValue : defaultValue;
            StrengthControlMemories.erase( stateKey );
        }
        return true;
    }

    const char* GetLocalizedOffText()
    {
        const auto language = Engine::GAPI
            ? Engine::GAPI->GetRendererState().RendererSettings.D3D11Language
            : GothicRendererSettings::D3D11_LANGUAGE_ENGLISH;
        switch ( language ) {
        case GothicRendererSettings::D3D11_LANGUAGE_GERMAN:  return reinterpret_cast<const char*>( u8"Aus" );
        case GothicRendererSettings::D3D11_LANGUAGE_POLISH:  return reinterpret_cast<const char*>( u8"Wy\u0142." );
        case GothicRendererSettings::D3D11_LANGUAGE_RUSSIAN: return reinterpret_cast<const char*>( u8"\u0412\u044B\u043A\u043B." );
        default: return "Off";
        }
    }

    bool CoupledStrengthSlider(
        const char* sliderLabel, const char* stateKey, bool* enabled, float* normalizedValue )
    {
        char valueText[16] = {};
        const bool isOff = !*enabled || *normalizedValue <= 0.0f;
        if ( isOff ) {
            std::snprintf( valueText, sizeof( valueText ), "%s", GetLocalizedOffText() );
        } else {
            std::snprintf( valueText, sizeof( valueText ), "%.2f", *normalizedValue );
        }
        if ( !SliderNormalizedUiStrength( sliderLabel, normalizedValue, !*enabled, valueText ) ) {
            return false;
        }

        if ( *normalizedValue <= 0.0f ) {
            *normalizedValue = 0.0f;
            *enabled = false;
            StrengthControlMemories.erase( stateKey );
        } else {
            *enabled = true;
            StrengthControlMemories.erase( stateKey );
        }
        return true;
    }


    int SnapRenderScalePercentNonFSR( int value )
    {
        const int clamped = std::clamp( value, 100, 200 );
        return 100 + ((clamped - 100 + 2) / 5) * 5;
    }

    bool SliderRenderScalePercentNonFSR( const char* label, int* value )
    {
        *value = SnapRenderScalePercentNonFSR( *value );
        int index = (*value - 100) / 5;
        char display[16];
        std::snprintf( display, sizeof(display), "%d%%", *value );
        if ( SliderSteppedIndex( label, &index, 20, false, 0, display ) ) {
            *value = 100 + index * 5;
            return true;
        }
        return false;
    }

    float SnapDisplayTuningStrength( float value )
    {
        const float clamped = std::clamp( value, 0.0f, 2.0f );
        const int step = std::clamp( static_cast<int>(clamped * 20.0f + 0.5f), 0, 40 );
        return static_cast<float>(step) * 0.05f;
    }

    bool SliderDisplayTuningStrength( const char* label, float* value )
    {
        *value = SnapDisplayTuningStrength( *value );
        int index = std::clamp( static_cast<int>(*value * 20.0f + 0.5f), 0, 40 );
        char display[16];
        std::snprintf( display, sizeof(display), "%.2f", *value );
        if ( SliderSteppedIndex( label, &index, 40, false, 20, display ) ) {
            *value = static_cast<float>(index) * 0.05f;
            return true;
        }
        return false;
    }
}

void ApplyFeatureLevel10Downgrades(GothicRendererSettings& s);

void ImGuiShim::Init(
    HWND Window,
    const Microsoft::WRL::ComPtr<ID3D11Device1>& device,
    const Microsoft::WRL::ComPtr<ID3D11DeviceContext1>& context
)
{ 
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ApplyGD3D11DarkStyle();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.LogFilename = NULL;
    OutputWindow = Window;
    ImGui_ImplWin32_Init( OutputWindow );
    ImGui_ImplDX11_Init( device.Get(), context.Get() );

    Initiated = true;

    std::vector<DisplayModeInfo> modes;
    Engine::GraphicsEngine->GetDisplayModeList( &modes );
    Resolutions.clear();
    for ( auto it = modes.rbegin(); it != modes.rend(); ++it ) {
        std::string s = std::to_string( (*it).Width ) + "x" + std::to_string( (*it).Height );
        Resolutions.emplace_back( std::make_pair(INT2((*it).Width, (*it).Height), s) );
    }

    ImFontConfig config = { };
    config.MergeMode = false;
    const auto path = std::filesystem::current_path();
    const auto fontpath = path / "system" / "Remaster" / "Fonts" / "Lato-Semibold.ttf";

    static const ImWchar polishRanges[] = {
        0x0100, 0x017F, // Latin Extended-A (Polish, etc.)
        0,
    };
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges( io.Fonts->GetGlyphRangesDefault() );
    builder.AddRanges( io.Fonts->GetGlyphRangesCyrillic() );
    builder.AddRanges( polishRanges );
    static ImVector<ImWchar> fontGlyphRanges;
    fontGlyphRanges.clear();
    builder.BuildRanges( &fontGlyphRanges );

    io.Fonts->AddFontFromFileTTF( fontpath.string().c_str(), 20.0f, &config, fontGlyphRanges.Data );
}


ImGuiShim::~ImGuiShim()
{
    if ( Initiated ) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
}

void ImGuiShim::RenderLoop()
{
    if ( !Initiated || !Engine::GraphicsEngine || !Engine::GAPI ) {
        return;
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();

    if ( SettingsVisible && OutputWindow ) {
        POINT cursorPos = {};
        float clientWidth = 0.0f;
        float clientHeight = 0.0f;
        float uiScale = 1.0f;
        if ( GetSettingsUiGeometry( OutputWindow, clientWidth, clientHeight, uiScale, &cursorPos ) ) {
            const INT2 backbuffer = Engine::GraphicsEngine->GetBackbufferResolution();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2( clientWidth / uiScale, clientHeight / uiScale );
            io.DisplayFramebufferScale = ImVec2(
                static_cast<float>( std::max( 1, backbuffer.x ) ) / io.DisplaySize.x,
                static_cast<float>( std::max( 1, backbuffer.y ) ) / io.DisplaySize.y );
            io.AddMousePosEvent( cursorPos.x / uiScale, cursorPos.y / uiScale );

            // After Alt+Tab / Alt+F11 back into Gothic, Windows mouse button messages may be
            // suppressed or dropped while cursor polling still updates hover. Sync LMB/RMB state
            // directly from GetAsyncKeyState when our window is foreground and cursor is inside client area.
            const bool isForeground = (GetForegroundWindow() == OutputWindow);
            if ( isForeground ) {
                if ( io.AppFocusLost ) {
                    io.AddFocusEvent( true );
                }
                const bool inClient = cursorPos.x >= 0 && cursorPos.y >= 0
                    && cursorPos.x < static_cast<LONG>(clientWidth)
                    && cursorPos.y < static_cast<LONG>(clientHeight);
                const bool lmbDown = inClient && ((GetAsyncKeyState( VK_LBUTTON ) & 0x8000) != 0);
                const bool rmbDown = inClient && ((GetAsyncKeyState( VK_RBUTTON ) & 0x8000) != 0);
                if ( lmbDown != io.MouseDown[0] ) {
                    io.AddMouseButtonEvent( 0, lmbDown );
                }
                if ( rmbDown != io.MouseDown[1] ) {
                    io.AddMouseButtonEvent( 1, rmbDown );
                }
            }
        }
    }
    ImGui::NewFrame();

    // Keep the F11 settings cursor on the OS cursor path; an ImGui-drawn cursor only updates with game frames.
    ImGui::GetIO().MouseDrawCursor = !SettingsVisible && GetIsActive()
        && INT2( ImGui::GetMainViewport()->Size.x, ImGui::GetMainViewport()->Size.y ) != Engine::GraphicsEngine->GetResolution();

    static zSTRING GDX_IMGUI_BEGINFRAME = "GDX_IMGUI_BEGINFRAME";
    static zSTRING GDX_IMGUI_ENDFRAME = "GDX_IMGUI_ENDFRAME";
    static int beginFrameFn = -1;
    static int endFrameFn = -1;
    static int retryFindFuncs = 121;

    zCParser* parser = zCParser::GetParser();

    if ( parser && retryFindFuncs > 120 ) {
        if ( beginFrameFn == -1 ) { beginFrameFn = parser->GetIndex( GDX_IMGUI_BEGINFRAME ); }
        if ( endFrameFn == -1 ) { endFrameFn = parser->GetIndex( GDX_IMGUI_ENDFRAME ); }
        retryFindFuncs = 0;
    }

    if ( !parser || beginFrameFn == -1 || endFrameFn == -1 ) {
        retryFindFuncs++;
    }

    LibShowBlockingThisFrame = false;
    LibShowNonBlockingThisFrame = false;
    if ( parser && beginFrameFn != -1 ) {
        parser->CallFunc( beginFrameFn );
    }

    auto oldSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool settingsWasVisible = SettingsVisible;
    if ( settingsWasVisible ) {
        RenderSettingsWindow();
    }

    if ( memcmp( &oldSettings, &Engine::GAPI->GetRendererState().RendererSettings, sizeof( GothicRendererSettings ) ) != 0 ) {
        auto& currentSettings = Engine::GAPI->GetRendererState().RendererSettings;
        SyncGraphicsPresetSelection( currentSettings );
        if ( FeatureLevel10Compatibility ) {
            ApplyFeatureLevel10Downgrades( currentSettings );
        }
        if ( settingsWasVisible ) {
            m_settingsSavePending = true;
        }
    }
    if ( m_settingsSavePending && ( !SettingsVisible || !ImGui::IsAnyItemActive() ) ) {
        if ( Engine::GAPI ) {
            try {
                Engine::GAPI->SaveMenuSettings( MENU_SETTINGS_FILE );
            } catch ( ... ) {
                LogError() << "ImGuiShim: Exception while saving menu settings.";
            }
        }
        m_settingsSavePending = false;
    }
    if ( GetBlockGameInput() != m_lastFrameBlockGameInput ) {
        m_lastFrameBlockGameInput = GetBlockGameInput();
        D3D11GraphicsEngine::UpdateShouldBlockGameInput();
    }

    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData( ImGui::GetDrawData() );
    D3D11PipelineStateCache::InvalidateAll();

    if ( parser && endFrameFn != -1 ) {
        parser->CallFunc( endFrameFn );
    }
}

bool ImGuiShim::GetIsActive() {
    return Initiated && (
        SettingsVisible
        || LibShowBlockingThisFrame
        || LibShowNonBlockingThisFrame
    );
}

bool ImGuiShim::GetBlockGameInput()
{
    if ( !GetIsActive() ) {
        return false;
    }
    if ( SettingsVisible
        || LibShowBlockingThisFrame ) {
        return true;
        }
    return false;
}

LRESULT ImGuiShim::OnWindowMessage( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam )
{
    if ( msg == WM_KILLFOCUS && Initiated ) {
        ImGuiIO& io = ImGui::GetIO();
        io.ClearInputKeys();
        io.AddMousePosEvent( -FLT_MAX, -FLT_MAX );
        for ( int i = 0; i < ImGuiMouseButton_COUNT; i++ ) {
            io.AddMouseButtonEvent( i, false );
            io.MouseDown[i] = false;
        }
    }

    if ( Initiated && GetIsActive() )
    {
        if ( SettingsVisible && IsMouseActionMessage( msg ) ) {
            float clientWidth = 0.0f;
            float clientHeight = 0.0f;
            float uiScale = 1.0f;
            POINT cursorPos = {};
            if ( GetSettingsUiGeometry( hWnd, clientWidth, clientHeight, uiScale, &cursorPos ) ) {
                ImGui::GetIO().AddMousePosEvent( cursorPos.x / uiScale, cursorPos.y / uiScale );
            }
        }
        return ImGui_ImplWin32_WndProcHandler( hWnd, msg, wParam, lParam );
    }
    return 0;
}

void ImGuiShim::OnResize( INT2 newSize )
{
    if ( !Engine::GraphicsEngine ) {
        return;
    }

    CurrentResolution = newSize;
    if ( SettingsVisible ) {
        m_centerSettingsWindowFrames = 3;
    }

    std::vector<DisplayModeInfo> modes;
    Engine::GraphicsEngine->GetDisplayModeList( &modes );
    Resolutions.clear();
    for ( auto it = modes.rbegin(); it != modes.rend(); ++it ) {
        std::string s = std::to_string( (*it).Width ) + "x" + std::to_string( (*it).Height );
        Resolutions.emplace_back( std::make_pair(INT2((*it).Width, (*it).Height), s) );
    }
}

static void SetWrappedItemTooltip( const char* text );

template <typename Items, typename T>
bool ImComboBoxC( const char* id, const Items& items, T* storage, const std::function<void()>& selected ) {
    if ( storage == nullptr || items.size() == 0 ) {
        return ImGui::BeginCombo( id, "invalid storage" );
    }
    std::pair<const char*, T> selectedItem = items[0];
    for ( auto& it : items ) {
        if ( it.second == *storage ) {
            selectedItem = it;
            break;
        }
    }
    if ( ImGui::BeginCombo( id, selectedItem.first ) ) {
        for ( size_t i = 0; i < items.size(); i++ ) {
            bool isSelected = (*storage == items[i].second);

            if ( ImGui::Selectable( items[i].first, isSelected ) ) {
                *storage = items[i].second;
                selected();
            }

            if ( isSelected ) {
                ImGui::SetItemDefaultFocus();
            }
        }
        return true;
    }
    return false;
}

template <typename Items, typename T>
bool ImComboBoxCT( const char* id, const Items& items, T* storage, const std::function<void()>& selected ) {
    if ( storage == nullptr || items.size() == 0 ) {
        return ImGui::BeginCombo( id, "invalid storage" );
    }
    auto selectedItem = items[0];
    for ( auto& it : items ) {
        if ( std::get<1>( it ) == *storage ) {
            selectedItem = it;
            break;
        }
    }
    if ( ImGui::BeginCombo( id, std::get<0>( selectedItem )) ) {
        for ( size_t i = 0; i < items.size(); i++ ) {
            bool isSelected = (*storage == std::get<1>( items[i] ));

            if ( ImGui::Selectable( std::get<0>( items[i] ), isSelected ) ) {
                *storage = std::get<1>( items[i] );
                selected();
            }
            if ( std::get<2>(items[i]) ) {
                SetWrappedItemTooltip( std::get<2>( items[i] ) );
            }

            if ( isSelected ) {
                ImGui::SetItemDefaultFocus();
            }
        }
        return true;
    }
    return false;
}

template <typename Items, typename T>
bool ImComboBox( const char* id, const Items& items, T* storage ) {
    if ( storage == nullptr || items.size() == 0 ) {
        return ImGui::BeginCombo( id, "invalid storage" );
    }
    std::pair<const char*, T> selectedItem = items[0];
    for ( auto& it : items ) {
        if ( it.second == *storage ) {
            selectedItem = it;
            break;
        }
    }
    if ( ImGui::BeginCombo( id, selectedItem.first ) ) {
        for ( size_t i = 0; i < items.size(); i++ ) {
            bool isSelected = (*storage == items[i].second);

            if ( ImGui::Selectable( items[i].first, isSelected ) ) {
                *storage = items[i].second;
            }

            if ( isSelected ) {
                ImGui::SetItemDefaultFocus();
            }
        }
        return true;
    }
    return false;
}

void ImText( const char* label, const ImVec2& size ) {
    const float height = size.y > 0.0f ? size.y : ImGui::GetFrameHeight();
    ImGui::Dummy( ImVec2( size.x, height ) );
    const ImVec2 minPt = ImGui::GetItemRectMin();
    const ImVec2 textSize = ImGui::CalcTextSize( label );
    const float textX = minPt.x + 2.0f;
    const float textY = minPt.y + (height - textSize.y) * 0.5f;
    ImGui::GetWindowDrawList()->AddText(
        ImVec2( textX, textY ),
        ImGui::GetColorU32( ImVec4( 0.74f, 0.79f, 0.86f, 1.0f ) ),
        label );
}

void ApplyFeatureLevel10Downgrades(GothicRendererSettings& s) {
    // one 4k texture, 1/2 2k textures max.
    s.NumShadowCascades = s.GetStoredShadowCascadeCount();
    if ( s.AntiAliasingMode == GothicRendererSettings::AA_FSR3
        || s.AntiAliasingMode == GothicRendererSettings::AA_SMAA
        || s.Upscaler == GothicRendererSettings::UPSCALER_FSR_3 ) {
        s.AntiAliasingMode = GothicRendererSettings::AA_NONE;
        s.Upscaler = GothicRendererSettings::UPSCALER_DEFAULT;
        s.ResolutionScalePercent = 100;
        s.SharpenFactor = 0.2f;
    }
    s.AoMode = AOMode::AO_NONE;
    s.NormalizeGodRayMode( true );
    if ( s.CSMShadowKernel == GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCSS ) {
        // The FL10/atlas shader variant intentionally has no PCSS path.
        s.CSMShadowKernel = GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
    }
    const int activeCascades = s.GetEffectiveShadowCascadeCount();
    if ( activeCascades >= 2 ) {
        s.DebugSettings.ShadowCascades.Lambda = D3D11ShadowMap::lambdaBiasTable[activeCascades].lambda;
        s.DebugSettings.ShadowCascades.Bias = D3D11ShadowMap::lambdaBiasTable[activeCascades].bias;
    }
}

namespace
{
    constexpr float OBJECT_DRAW_DISTANCE_MIN_KM = 2.5f;
    constexpr float OBJECT_DRAW_DISTANCE_MAX_KM = 25.0f;
    constexpr int OBJECT_DRAW_DISTANCE_UI_MIN = 1;
    constexpr int OBJECT_DRAW_DISTANCE_UI_MAX = 10;

    float ObjectDrawDistanceUiToMeters( int value ) {
        const int clamped = std::clamp( value, OBJECT_DRAW_DISTANCE_UI_MIN, OBJECT_DRAW_DISTANCE_UI_MAX );
        const float t = static_cast<float>(clamped - OBJECT_DRAW_DISTANCE_UI_MIN)
            / static_cast<float>(OBJECT_DRAW_DISTANCE_UI_MAX - OBJECT_DRAW_DISTANCE_UI_MIN);
        return (OBJECT_DRAW_DISTANCE_MIN_KM + t * (OBJECT_DRAW_DISTANCE_MAX_KM - OBJECT_DRAW_DISTANCE_MIN_KM)) * 1000.0f;
    }

    int ObjectDrawDistanceMetersToUi( float meters ) {
        const float km = std::clamp( meters / 1000.0f, OBJECT_DRAW_DISTANCE_MIN_KM, OBJECT_DRAW_DISTANCE_MAX_KM );
        const float t = (km - OBJECT_DRAW_DISTANCE_MIN_KM) / (OBJECT_DRAW_DISTANCE_MAX_KM - OBJECT_DRAW_DISTANCE_MIN_KM);
        return std::clamp( static_cast<int>(std::round(OBJECT_DRAW_DISTANCE_UI_MIN + t * (OBJECT_DRAW_DISTANCE_UI_MAX - OBJECT_DRAW_DISTANCE_UI_MIN))),
            OBJECT_DRAW_DISTANCE_UI_MIN, OBJECT_DRAW_DISTANCE_UI_MAX );
    }

    bool UsesTemporalSharpeningBoost( const GothicRendererSettings& s ) {
        return s.AntiAliasingMode == GothicRendererSettings::E_AntiAliasingMode::AA_FSR3;
    }

    void ApplyAntiAliasingDependentSettings( GothicRendererSettings& s ) {
        s.SharpenFactor = UsesTemporalSharpeningBoost( s ) ? 1.0f : 0.2f;
    }

}
namespace {
    bool IsWindEffectsControlVisible() {
#ifdef BUILD_GOTHIC_2_6_fix
        return true;
#elif defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        return haveWindAnimations;
#else
        return false;
#endif
    }
    bool ShadowQualityMatchesGivenProfile(
        const GothicRendererSettings& settings,
        GothicRendererSettings::E_ShadowQuality quality ) {
        GothicRendererSettings profile = settings;
        profile.ShadowQuality = quality;
        profile.ApplyShadowQualitySettings();

        return settings.EnableShadows == profile.EnableShadows
            && settings.ShadowMapSize == profile.ShadowMapSize
            && settings.CSMShadowKernel == profile.CSMShadowKernel
            && settings.NumShadowCascades == profile.NumShadowCascades
            && std::abs( settings.WorldShadowRangeScale - profile.WorldShadowRangeScale ) < 0.0001f
            && settings.ShadowCascadePCFLimit == profile.ShadowCascadePCFLimit
            && std::abs( settings.ShadowSoftness - profile.ShadowSoftness ) < 0.0001f
            && std::abs( settings.PointlightShadowSoftness - profile.PointlightShadowSoftness ) < 0.0001f
            && settings.EnablePointlightShadows == profile.EnablePointlightShadows
            && settings.PointlightShadowMapSize == profile.PointlightShadowMapSize
            && settings.PointlightShadowKernel == profile.PointlightShadowKernel
            && settings.EnablePointlightDynamicCasters == profile.EnablePointlightDynamicCasters;
    }

    bool DetectMatchingShadowQualityPreset(
        const GothicRendererSettings& settings,
        GothicRendererSettings::E_ShadowQuality& outQuality ) {
        constexpr GothicRendererSettings::E_ShadowQuality presets[] = {
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_OFF,
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_LOW,
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_MEDIUM,
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_HIGH,
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH,
            GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_EXTREME,
        };
        for ( const auto preset : presets ) {
            if ( ShadowQualityMatchesGivenProfile( settings, preset ) ) {
                outQuality = preset;
                return true;
            }
        }
        return false;
    }

    bool ShadowQualityMatchesProfile( const GothicRendererSettings& settings ) {
        return ShadowQualityMatchesGivenProfile(
            settings,
            GothicRendererSettings::ShadowQualityOrDefault( static_cast<int>(settings.ShadowQuality) ) );
    }

    void ResetShadowOverridesToCurrentQuality( GothicRendererSettings& settings ) {
        settings.ApplyShadowQualitySettings();
    }

    void ResetAllAdvancedOverridesToCurrentProfile( GothicRendererSettings& settings ) {
        ResetShadowOverridesToCurrentQuality( settings );
        settings.AdvancedPerformanceOptions = false;
        settings.AdvancedCityWindowTransparency = true;
        settings.AdvancedBacklitVegetation = true;
        settings.XegtaoSettings = XeGTAOConfig{};
        // Vegetation Push is an Advanced-only override. Its normal/default
        // value is enabled and is not owned by any graphics preset.
        settings.HeroAffectsObjects = true;
        settings.EnableFootsteps = true;
        settings.AdvancedDisplacementMapsEnabled = true;
        settings.NormalmapConvention = GothicRendererSettings::NORMALMAP_DIRECTX;
        settings.DisplacementPolarity = GothicRendererSettings::DISPLACEMENT_STANDARD;
        settings.AdvancedNormalmapStrength = 1.0f;
        settings.AdvancedDisplacementStrength = 1.0f;
        settings.ApplyWeatherSystemSettings();
    }

}
struct GraphicsPresetComparable {
    int textureMaxSize;
    int ShadowQuality;
    float ShadowSoftness;
    float PointlightShadowSoftness;
    bool ShadowQualityCustom;
    int AoMode;
    bool EnableDoF;
    bool EnableFootsteps;
    int WindEffectsEnabled;
    bool EnableGodRays;
    bool AllowNormalmaps;
    float SurfaceDetailStrength;
    bool AdvancedDisplacementMapsEnabled;
    int NormalmapConvention;
    int DisplacementPolarity;
    float AdvancedNormalmapStrength;
    float AdvancedDisplacementStrength;
    bool EnableSSR;
    float SSRStrength;
    int GrassDetailsLevel;
    bool HeroAffectsObjects;
    bool AdvancedWaterAnimation;
    bool AdvancedCityWindowTransparency;
    bool AdvancedBacklitVegetation;
    int XegtaoQuality;
    int XegtaoDenoise;
    float XegtaoRadius;
    int OutdoorSmallVobDrawDistance;
    int SectionDrawRadius;
    float AOStrength;
    float DoFBokehRadius;
    float GodRayStrength;
    float WindEffectsStrength;
};

GraphicsPresetComparable MakeGraphicsPresetComparable(
    const GothicRendererSettings& s ) {
    const bool advancedActive = s.AdvancedPerformanceOptions;
    const GothicRendererSettings defaultProfile = [&s] {
        GothicRendererSettings p = s;
        p.ApplyShadowQualitySettings();
        return p;
    }();
    const XeGTAOConfig defaultXegtao{};

    return {
        s.textureMaxSize,
        static_cast<int>(s.ShadowQuality),
        advancedActive ? s.ShadowSoftness : defaultProfile.ShadowSoftness,
        advancedActive ? s.PointlightShadowSoftness : defaultProfile.PointlightShadowSoftness,
        advancedActive ? !ShadowQualityMatchesProfile( s ) : false,
        static_cast<int>(s.AoMode),
        s.EnableDoF,
        s.GetEffectiveFootsteps(),
        IsWindEffectsControlVisible() ? static_cast<int>( s.WindEffectsEnabled ) : 0,
        s.EnableGodRays,
        s.AllowNormalmaps,
        s.GetEffectiveSurfaceDetailStrength(),
        advancedActive ? s.AdvancedDisplacementMapsEnabled : true,
        static_cast<int>(s.GetEffectiveNormalmapConvention()),
        static_cast<int>(s.GetEffectiveDisplacementPolarity()),
        advancedActive ? (s.AllowNormalmaps ? std::clamp( s.AdvancedNormalmapStrength, 0.0f, 2.0f ) : 0.0f) : 1.0f,
        advancedActive ? (s.AdvancedDisplacementMapsEnabled ? std::clamp( s.AdvancedDisplacementStrength, 0.0f, 2.0f ) : 0.0f) : 1.0f,
        s.EnableSSR,
        s.SSRStrength,
        s.GrassDetailsLevel,
        advancedActive ? s.HeroAffectsObjects : true,
        s.AdvancedWaterAnimation,
        advancedActive ? s.AdvancedCityWindowTransparency : true,
        advancedActive ? s.AdvancedBacklitVegetation : true,
        advancedActive ? s.XegtaoSettings.QualityLevel : defaultXegtao.QualityLevel,
        advancedActive ? s.XegtaoSettings.DenoisePasses : defaultXegtao.DenoisePasses,
        advancedActive ? s.XegtaoSettings.Radius : defaultXegtao.Radius,
        ObjectDrawDistanceMetersToUi(
            s.OutdoorSmallVobDrawRadius ),
        s.SectionDrawRadius,
        s.AOStrength,
        s.DoFBokehRadius,
        s.GodRayStrength,
        IsWindEffectsControlVisible() ? s.WindEffectsStrength : 0.0f,
    };
}

bool GraphicsPresetComparableEqual(
    const GraphicsPresetComparable& a,
    const GraphicsPresetComparable& b ) {
    return a.textureMaxSize == b.textureMaxSize
        && a.ShadowQuality == b.ShadowQuality
        && a.ShadowSoftness == b.ShadowSoftness
        && a.PointlightShadowSoftness == b.PointlightShadowSoftness
        && a.ShadowQualityCustom == b.ShadowQualityCustom
        && a.AoMode == b.AoMode
        && a.EnableDoF == b.EnableDoF
        && a.EnableFootsteps == b.EnableFootsteps
        && a.WindEffectsEnabled == b.WindEffectsEnabled
        && a.EnableGodRays == b.EnableGodRays
        && a.AllowNormalmaps == b.AllowNormalmaps
        && a.SurfaceDetailStrength == b.SurfaceDetailStrength
        && a.AdvancedDisplacementMapsEnabled == b.AdvancedDisplacementMapsEnabled
        && a.NormalmapConvention == b.NormalmapConvention
        && a.DisplacementPolarity == b.DisplacementPolarity
        && std::abs( a.AdvancedNormalmapStrength - b.AdvancedNormalmapStrength ) < 0.0001f
        && std::abs( a.AdvancedDisplacementStrength - b.AdvancedDisplacementStrength ) < 0.0001f
        && a.EnableSSR == b.EnableSSR
        && a.SSRStrength == b.SSRStrength
        && a.GrassDetailsLevel == b.GrassDetailsLevel
        && a.HeroAffectsObjects == b.HeroAffectsObjects
        && a.AdvancedWaterAnimation == b.AdvancedWaterAnimation
        && a.AdvancedCityWindowTransparency == b.AdvancedCityWindowTransparency
        && a.AdvancedBacklitVegetation == b.AdvancedBacklitVegetation
        && a.XegtaoQuality == b.XegtaoQuality
        && a.XegtaoDenoise == b.XegtaoDenoise
        && std::abs( a.XegtaoRadius - b.XegtaoRadius ) < 0.0001f
        && a.OutdoorSmallVobDrawDistance
            == b.OutdoorSmallVobDrawDistance
        && a.SectionDrawRadius == b.SectionDrawRadius
        && a.AOStrength == b.AOStrength
        && a.DoFBokehRadius == b.DoFBokehRadius
        && a.GodRayStrength == b.GodRayStrength
        && a.WindEffectsStrength == b.WindEffectsStrength;
}

void ApplyGraphicsPresets( GothicRendererSettings& s, bool applyRuntimeUpdates = true ) {
    const auto preset = s.GraphicsPreset;
    if ( preset == GothicRendererSettings::E_GraphicsPreset::GRAPHICS_CUSTOM ) {
        return;
    }

    const int prevTextureMaxSize = s.textureMaxSize;
    const bool prevAllowNormalmaps = s.AllowNormalmaps;

    // Presets own the quality controls displayed below the menu separator and
    // are the reset source for all Advanced overrides.
    s.EnableGodRays = true;
    s.EnableSSR = true;
    s.SSRStrength = 1.0f;
    s.GrassDetailsLevel = 4;
    s.AdvancedWaterAnimation = true;

    // Reset all visible effect strengths to their normalized UI defaults.
    s.AOStrength = 1.0f;
    s.GodRayStrength = 1.0f;
    s.DoFBokehRadius = 3.5f;
    if ( IsWindEffectsControlVisible() ) s.WindEffectsStrength = 1.0f;
    s.SurfaceDetailStrength = 1.0f;

    switch ( preset ) {
    case GothicRendererSettings::GRAPHICS_LOW:
        s.ShadowQuality = GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_LOW;
        s.AoMode = AOMode::AO_XEGTAO;
        s.EnableDoF = false;
        if ( IsWindEffectsControlVisible() ) s.WindEffectsEnabled = GothicRendererSettings::EWindEffectsState::ENABLED;
        s.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( 3 );
        s.SectionDrawRadius = 3;
        s.textureMaxSize = static_cast<int>(TX_QUALITY::High);
        s.AllowNormalmaps = false;
        s.EnableSSR = true;
        s.SSRStrength = 1.0f;
        s.EnableGodRays = true;
        s.GrassDetailsLevel = 2;
        s.AdvancedWaterAnimation = false;
        break;
    case GothicRendererSettings::GRAPHICS_MEDIUM:
        s.ShadowQuality = GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_MEDIUM;
        s.AoMode = AOMode::AO_XEGTAO;
        s.EnableDoF = true;
        if ( IsWindEffectsControlVisible() ) s.WindEffectsEnabled = GothicRendererSettings::EWindEffectsState::ENABLED;
        s.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( 5 );
        s.SectionDrawRadius = 5;
        s.textureMaxSize = static_cast<int>(TX_QUALITY::MAX);
        s.AllowNormalmaps = true;
        s.EnableSSR = true;
        s.SSRStrength = 1.0f;
        s.GrassDetailsLevel = 4;
        break;
    case GothicRendererSettings::GRAPHICS_HIGH:
        s.ShadowQuality = GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_HIGH;
        s.AoMode = AOMode::AO_XEGTAO;
        s.EnableDoF = true;
        if ( IsWindEffectsControlVisible() ) s.WindEffectsEnabled = GothicRendererSettings::EWindEffectsState::ENABLED;
        s.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( 7 );
        s.SectionDrawRadius = 7;
        s.textureMaxSize = static_cast<int>(TX_QUALITY::MAX);
        s.AllowNormalmaps = true;
        s.EnableSSR = true;
        s.SSRStrength = 1.0f;
        break;
    case GothicRendererSettings::GRAPHICS_VERY_HIGH:
        s.ShadowQuality = GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH;
        s.AoMode = AOMode::AO_XEGTAO;
        s.EnableDoF = true;
        if ( IsWindEffectsControlVisible() ) s.WindEffectsEnabled = GothicRendererSettings::EWindEffectsState::ENABLED;
        s.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( 9 );
        s.SectionDrawRadius = 9;
        s.textureMaxSize = static_cast<int>(TX_QUALITY::MAX);
        s.AllowNormalmaps = true;
        s.EnableSSR = true;
        s.SSRStrength = 1.0f;
        break;
    default:
        return;
    }
    s.NormalizeGodRayMode( FeatureLevel10Compatibility );
    if ( !s.EnableSSR ) s.SSRStrength = 0.0f;
    if ( s.AoMode == AOMode::AO_NONE ) s.AOStrength = 0.0f;
    if ( !s.EnableGodRays ) s.GodRayStrength = 0.0f;
    if ( !s.EnableDoF ) s.DoFBokehRadius = 0.0f;
    if ( IsWindEffectsControlVisible() && !s.AreWindEffectsEnabled() ) s.WindEffectsStrength = 0.0f;
    if ( !s.AllowNormalmaps ) s.SurfaceDetailStrength = 0.0f;

    // Selecting a named graphics preset is a full reset boundary for all
    // Advanced overrides. The profile values become the current effective
    // values and are also the values shown by the disabled controls.
    ResetAllAdvancedOverridesToCurrentProfile( s );

    if ( FeatureLevel10Compatibility ) {
        // Preset dependency stays inside the visible AO control; display/AA settings
        // are handled by the normal hardware compatibility path outside the preset.
        s.AoMode = AOMode::AO_NONE;
        s.AOStrength = 0.0f;
    }

    s.EnableParallaxOcclusionMapping = s.AllowNormalmaps;

    if ( applyRuntimeUpdates ) {
        if ( s.textureMaxSize != prevTextureMaxSize ) {
            Engine::GAPI->UpdateTextureMaxSize();
        }
        if ( s.AllowNormalmaps && (!prevAllowNormalmaps || s.textureMaxSize != prevTextureMaxSize) ) {
            Engine::GAPI->ReloadSurfaceDetailMaps();
        }
    }
}

bool GraphicsPresetMatchesCurrentSettings( const GothicRendererSettings& settings ) {
    if ( settings.GraphicsPreset == GothicRendererSettings::GRAPHICS_CUSTOM ) {
        return false;
    }

    GothicRendererSettings expected = settings;
    expected.GraphicsPreset = settings.GraphicsPreset;
    ApplyGraphicsPresets( expected, false );
    return GraphicsPresetComparableEqual(
        MakeGraphicsPresetComparable( settings ),
        MakeGraphicsPresetComparable( expected ) );
}

void SyncGraphicsPresetSelection( GothicRendererSettings& s ) {
    if ( GraphicsPresetMatchesCurrentSettings( s ) ) {
        return;
    }

    const GothicRendererSettings::E_GraphicsPreset presets[] = {
        GothicRendererSettings::GRAPHICS_LOW,
        GothicRendererSettings::GRAPHICS_MEDIUM,
        GothicRendererSettings::GRAPHICS_HIGH,
        GothicRendererSettings::GRAPHICS_VERY_HIGH,
    };

    for ( auto preset : presets ) {
        GothicRendererSettings expected = s;
        expected.GraphicsPreset = preset;
        ApplyGraphicsPresets( expected, false );
        if ( GraphicsPresetComparableEqual( MakeGraphicsPresetComparable( s ), MakeGraphicsPresetComparable( expected ) ) ) {
            s.GraphicsPreset = preset;
            return;
        }
    }

    s.GraphicsPreset = GothicRendererSettings::GRAPHICS_CUSTOM;
}
namespace
{
    void FixupSettings( GothicRendererSettings& s ) {
        s.FixupUpscalingSettings();
        s.WeatherSystem = GothicRendererSettings::WeatherSystemOrDefault( static_cast<int>(s.WeatherSystem) );
        if ( !s.AdvancedPerformanceOptions ) {
            s.ApplyWeatherSystemSettings();
        } else {
            s.PrecipitationMode = GothicRendererSettings::PrecipitationModeOrDefault( static_cast<int>(s.PrecipitationMode) );
            s.WeatherSnowCoverMode = GothicRendererSettings::SnowCoverModeOrDefault( static_cast<int>(s.WeatherSnowCoverMode) );
            if ( s.WeatherSnowCoverMode == GothicRendererSettings::SNOW_COVER_PERMANENT ) {
                s.PrecipitationMode = GothicRendererSettings::PRECIP_WINTER;
            }
            s.EnableRain = (s.PrecipitationMode != GothicRendererSettings::PRECIP_OFF);
        }
        s.WindEffectsEnabled = GothicRendererSettings::WindEffectsStateOrDefault(
            static_cast<int>( s.WindEffectsEnabled ) );
        s.AoMode = GothicRendererSettings::AmbientOcclusionModeOrDefault( static_cast<int>( s.AoMode ) );
        s.GraphicsPreset = GothicRendererSettings::GraphicsPresetOrDefault(
            static_cast<int>(s.GraphicsPreset) );
        s.D3D11Language = GothicRendererSettings::D3D11LanguageOrDefault(
            static_cast<int>( s.D3D11Language ) );
        s.LimitLightIntesity = true;
        s.ShadowFilterMode = FeatureLevel10Compatibility
            ? GothicRendererSettings::E_ShadowFilterMode::SHADOW_FILTER_SIMPLE
            : GothicRendererSettings::E_ShadowFilterMode::SHADOW_FILTER_PCSS;
        s.EnableWaterAnimation = true;
        s.EnableSSS = true;
        s.SSSIntensity = 1.0f;
        s.EnableParallaxOcclusionMapping = s.AllowNormalmaps;
        // Disabled coupled controls must always display their true zero effect state.
        if ( s.AoMode == AOMode::AO_NONE ) s.AOStrength = 0.0f;
        s.NormalizeGodRayMode( FeatureLevel10Compatibility );
        if ( !s.EnableGodRays ) s.GodRayStrength = 0.0f;
        if ( !s.EnableSSR ) s.SSRStrength = 0.0f;

        if ( !s.EnableDoF ) s.DoFBokehRadius = 0.0f;
        if ( !s.AreWindEffectsEnabled() ) s.WindEffectsStrength = 0.0f;
        s.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( ObjectDrawDistanceMetersToUi( s.OutdoorSmallVobDrawRadius ) );
        s.GrassDetailsLevel = std::clamp( s.GrassDetailsLevel, 0, 4 );
        s.ForceFOV = false;
        s.FOVHoriz = 100.0f;
        s.FOVVert = 100.0f;
    }
}

void ImGuiShim::OnSettingsOpened() {
    m_centerSettingsWindowFrames = 3;
    ResetStrengthControlMemories();
    if ( Engine::GAPI ) {
        Engine::GAPI->RefreshAvailableNormalmapsCache();
    }
}

static void SetWrappedItemTooltip( const char* text ) {
    if ( text && text[0] != '\0'
        && ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
        if ( ImGui::BeginTooltip() ) {
            ImGui::PushTextWrapPos( ImGui::GetFontSize() * 24.0f );
            ImGui::TextUnformatted( text );
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
}

void ImGuiShim::RenderSettingsWindow()
{
    // Autosized settings by child objects & centered
    IM_ASSERT( ImGui::GetCurrentContext() != NULL && "Missing Dear ImGui context!" );
    IMGUI_CHECKVERSION();

    const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
    const INT2 windowSize(
        std::max( 1, static_cast<int>( std::round( displaySize.x ) ) ),
        std::max( 1, static_cast<int>( std::round( displaySize.y ) ) ) );
    auto& style = ImGui::GetStyle();
    const float framebufferWidth = static_cast<float>( windowSize.x );
    const float framebufferHeight = static_cast<float>( windowSize.y );
    const float menuScale = 1.0f;
    // Keep labels and controls the same width. The surrounding geometry still
    // follows the existing DPI/resolution scaling path above.
    const float labelWidth = std::round( 225.0f * menuScale );
    const float controlWidth = labelWidth;
    const ImVec2 scaledWindowPadding(
        std::round( (style.WindowPadding.x + 6.0f) * menuScale ),
        std::round( (style.WindowPadding.y + 6.0f) * menuScale ) );
    const ImVec2 scaledFramePadding(
        std::round( style.FramePadding.x * menuScale ),
        std::round( (style.FramePadding.y + 2.0f) * menuScale ) );
    const ImVec2 scaledItemSpacing(
        std::round( style.ItemSpacing.x * menuScale ),
        std::round( (style.ItemSpacing.y + 2.0f) * menuScale ) );
    ImVec2 buttonWidth( labelWidth, 0 );

    static const char* settingsLabel = "##GD3D11Settings";

    const ImVec2 maxSettingsWindowSize(
        std::max( 320.0f, framebufferWidth - 20.0f ),
        std::max( 240.0f, framebufferHeight - 20.0f ) );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, scaledWindowPadding );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, scaledFramePadding );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, scaledItemSpacing );
    ImGui::SetNextWindowSizeConstraints( ImVec2( 0.0f, 0.0f ), maxSettingsWindowSize );
    const bool centerSettingsWindow = m_centerSettingsWindowFrames > 0;
    if ( centerSettingsWindow ) {
        ImGui::SetNextWindowPos(
            ImVec2( windowSize.x / 2, windowSize.y / 2 ),
            ImGuiCond_Always,
            ImVec2( 0.5f, 0.5f ) );
    }
    if ( ImGui::Begin( settingsLabel, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar ) ) {
        ImGui::SetWindowFontScale( 1.0f );
        if ( centerSettingsWindow ) {
            const ImVec2 actualWindowSize = ImGui::GetWindowSize();
            ImGui::SetWindowPos( ImVec2(
                std::round( (framebufferWidth - actualWindowSize.x) * 0.5f ),
                std::round( (framebufferHeight - actualWindowSize.y) * 0.5f ) ),
                ImGuiCond_Always );
        }
        GothicRendererSettings& settings = Engine::GAPI->GetRendererState().RendererSettings;
        FixupSettings(settings);
        // Keep the displayed preset derived from the effective F11 values,
        // including values loaded from Settings.ini or changed externally.
        SyncGraphicsPresetSelection( settings );
        const auto Tr = [&settings]( const char* english, const auto* germanText, const auto* polishText, const auto* russianText ) -> const char* {
            switch ( settings.D3D11Language ) {
            case GothicRendererSettings::D3D11_LANGUAGE_GERMAN:  return reinterpret_cast<const char*>( germanText );
            case GothicRendererSettings::D3D11_LANGUAGE_POLISH:  return reinterpret_cast<const char*>( polishText );
            case GothicRendererSettings::D3D11_LANGUAGE_RUSSIAN: return reinterpret_cast<const char*>( russianText );
            default: return english;
            }
        };

        const std::array<std::pair<const char*, int>, 4> graphicsPresets = {{
            {Tr( "Low", u8"Niedrig", u8"Niski", u8"\u041D\u0438\u0437\u043A\u0438\u0439" ), GothicRendererSettings::E_GraphicsPreset::GRAPHICS_LOW},
            {Tr( "Medium", u8"Mittel", u8"\u015Aredni", u8"\u0421\u0440\u0435\u0434\u043D\u0438\u0439" ), GothicRendererSettings::E_GraphicsPreset::GRAPHICS_MEDIUM},
            {Tr( "High", u8"Hoch", u8"Wysoki", u8"\u0412\u044B\u0441\u043E\u043A\u0438\u0439" ), GothicRendererSettings::E_GraphicsPreset::GRAPHICS_HIGH},
            {Tr( "Very High", u8"Sehr hoch", u8"Bardzo wysoki", u8"\u041E\u0447\u0435\u043D\u044C \u0432\u044B\u0441\u043E\u043A\u0438\u0439" ), GothicRendererSettings::E_GraphicsPreset::GRAPHICS_VERY_HIGH},
        }};

        const bool graphicsPresetIsCustom = !GraphicsPresetMatchesCurrentSettings( settings );
        const char* graphicsPresetPreview = Tr( "Custom", u8"Individuell", u8"W\u0142asny", u8"\u0421\u0432\u043E\u0439" );
        if ( !graphicsPresetIsCustom ) {
            for ( const auto& preset : graphicsPresets ) {
                if ( preset.second == static_cast<int>(settings.GraphicsPreset) ) {
                    graphicsPresetPreview = preset.first;
                    break;
                }
            }
        }

        const float topHeaderGap = style.ItemSpacing.x;
        // Fixed (language-independent) header widths: Preset ends at 25% (labelWidth)
        // and Language ends at 50% (labelWidth + gap + controlWidth), with identical dropdown widths.
        const char* presetLabelText = Tr( "Preset", u8"Profil", u8"Profil", u8"\u041F\u0440\u043E\u0444\u0438\u043B\u044C" );
        const char* languageLabelText = Tr( "Language", u8"Sprache", u8"J\u0119zyk", u8"\u042F\u0437\u044B\u043A" );
        const float headerLabelWidth = std::round( 72.0f * menuScale );
        const float headerComboWidth = std::max( 1.0f, labelWidth - topHeaderGap - headerLabelWidth );
        const float profileLabelWidth = headerLabelWidth;
        const float languageLabelWidth = headerLabelWidth;
        const float profileComboWidth = headerComboWidth;
        const float languageComboWidth = headerComboWidth;
        ImText( presetLabelText, ImVec2( profileLabelWidth, 0.0f ) );
        ImGui::SameLine( 0.0f, topHeaderGap );

        ImGui::SetNextItemWidth( profileComboWidth );
        if ( ImGui::BeginCombo( "##GraphicsPreset", graphicsPresetPreview ) ) {
            for ( const auto& preset : graphicsPresets ) {
                const bool isSelected = static_cast<int>(settings.GraphicsPreset) == preset.second;
                if ( ImGui::Selectable( preset.first, isSelected ) ) {
                    ResetStrengthControlMemories();
                    settings.GraphicsPreset = static_cast<GothicRendererSettings::E_GraphicsPreset>(preset.second);
                    ApplyGraphicsPresets( settings );
                }
                if ( isSelected ) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        SetWrappedItemTooltip( Tr(
            "Applies a graphics profile and restores its Advanced values.",
            u8"Wendet ein Grafikprofil an und stellt dessen erweiterte Werte wieder her.",
            u8"Stosuje profil graficzny i przywraca jego zaawansowane warto\u015Bci.",
            u8"\u041F\u0440\u0438\u043C\u0435\u043D\u044F\u0435\u0442 \u043F\u0440\u043E\u0444\u0438\u043B\u044C \u0433\u0440\u0430\u0444\u0438\u043A\u0438 \u0438 \u0432\u043E\u0441\u0441\u0442\u0430\u043D\u0430\u0432\u043B\u0438\u0432\u0430\u0435\u0442 \u0435\u0433\u043E \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438." ) );

        ImGui::SameLine( 0.0f, topHeaderGap );
        ImText( languageLabelText, ImVec2( languageLabelWidth, 0.0f ) );
        ImGui::SameLine( 0.0f, topHeaderGap );
        ImGui::SetNextItemWidth( languageComboWidth );
        const char* languagePreview = "English";
        switch ( settings.D3D11Language ) {
        case GothicRendererSettings::D3D11_LANGUAGE_GERMAN:  languagePreview = "Deutsch"; break;
        case GothicRendererSettings::D3D11_LANGUAGE_POLISH:  languagePreview = "Polski"; break;
        case GothicRendererSettings::D3D11_LANGUAGE_RUSSIAN: languagePreview = reinterpret_cast<const char*>( u8"\u0420\u0443\u0441\u0441\u043A\u0438\u0439" ); break;
        default: languagePreview = "English"; break;
        }
        if ( ImGui::BeginCombo( "##D3D11Language", languagePreview ) ) {
            const std::array<std::pair<const char*, GothicRendererSettings::E_D3D11Language>, 4> languages = {{
                {"English", GothicRendererSettings::D3D11_LANGUAGE_ENGLISH},
                {"Deutsch", GothicRendererSettings::D3D11_LANGUAGE_GERMAN},
                {"Polski", GothicRendererSettings::D3D11_LANGUAGE_POLISH},
                {reinterpret_cast<const char*>( u8"\u0420\u0443\u0441\u0441\u043A\u0438\u0439" ), GothicRendererSettings::D3D11_LANGUAGE_RUSSIAN},
            }};
            for ( const auto& language : languages ) {
                const bool isSelected = settings.D3D11Language == language.second;
                if ( ImGui::Selectable( language.first, isSelected ) ) {
                    settings.D3D11Language = language.second;
                }
                if ( isSelected ) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        SetWrappedItemTooltip( Tr(
            "Sets the F11 menu language.",
            u8"Legt die Sprache des F11-Men\u00FCs fest.",
            u8"Ustawia j\u0119zyk menu F11.",
            u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u044F\u0437\u044B\u043A \u043C\u0435\u043D\u044E F11." ) );

        const float f11CloseButtonSize = ImGui::GetFrameHeight();
        const float f11CloseButtonX = std::max(
            0.0f, ImGui::GetWindowContentRegionMax().x - f11CloseButtonSize );
        const std::string versionText = "D3D11 Remaster v2.8";
        const ImVec2 versionTextSize = ImGui::CalcTextSize( versionText.c_str() );
        const char* advancedButtonText = Tr(
            "Advanced ...",
            u8"Erweitert ...",
            u8"Zaawansowane ...",
            u8"\u0414\u043E\u043F\u043E\u043B\u043D\u0438\u0442\u0435\u043B\u044C\u043D\u043E..." );
        const float languageComboEndLocalX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
        const float advancedButtonX = languageComboEndLocalX + topHeaderGap + 10.0f + labelWidth + topHeaderGap;
        const float advancedButtonWidth = std::max(
            1.0f, f11CloseButtonX - topHeaderGap - advancedButtonX );
        ImGui::SameLine( 0.0f, 0.0f );
        ImGui::SetCursorPosX( advancedButtonX );
        const float advPillRounding = ImGui::GetFrameHeight() * 0.5f;
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, advPillRounding );
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( 0.24f, 0.48f, 0.78f, 0.22f ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4( 0.30f, 0.58f, 0.92f, 0.36f ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4( 0.34f, 0.64f, 0.98f, 0.48f ) );
        ImGui::PushStyleColor( ImGuiCol_Border, ImVec4( 0.44f, 0.70f, 0.96f, 0.48f ) );
        const bool advancedClicked = ImGui::Button( advancedButtonText, ImVec2( advancedButtonWidth, 0.0f ) );
        {
            const ImVec2 bMin = ImGui::GetItemRectMin();
            const ImVec2 bMax = ImGui::GetItemRectMax();
            const float cy = (bMin.y + bMax.y) * 0.5f;
            const float ix = bMax.x - 13.0f;
            const ImU32 iconCol = ImGui::GetColorU32( ImVec4( 0.56f, 0.80f, 1.00f, 0.95f ) );
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddLine( ImVec2( ix - 3.5f, cy + 3.5f ), ImVec2( ix + 3.5f, cy - 3.5f ), iconCol, 1.5f );
            dl->AddLine( ImVec2( ix - 1.0f, cy - 3.5f ), ImVec2( ix + 3.5f, cy - 3.5f ), iconCol, 1.5f );
            dl->AddLine( ImVec2( ix + 3.5f, cy - 3.5f ), ImVec2( ix + 3.5f, cy + 1.0f ), iconCol, 1.5f );
        }
        ImGui::PopStyleColor( 4 );
        ImGui::PopStyleVar( 1 );
        if ( advancedClicked ) {
            ImGui::OpenPopup( "##AdvancedPerformance" );
        }
        SetWrappedItemTooltip( Tr(
            "Opens additional graphics options.",
            u8"\u00D6ffnet zus\u00E4tzliche Grafikeinstellungen.",
            u8"Otwiera dodatkowe opcje graficzne.",
            u8"\u041E\u0442\u043A\u0440\u044B\u0432\u0430\u0435\u0442 \u0434\u043E\u043F\u043E\u043B\u043D\u0438\u0442\u0435\u043B\u044C\u043D\u044B\u0435 \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438 \u0433\u0440\u0430\u0444\u0438\u043A\u0438." ) );
        ImGui::SameLine( 0.0f, topHeaderGap );
        ImGui::SetCursorPosX( f11CloseButtonX );
        if ( ImGui::Button( "X", ImVec2( f11CloseButtonSize, 0.0f ) ) ) {
            if ( Engine::GraphicsEngine ) {
                Engine::GraphicsEngine->OnUIEvent( BaseGraphicsEngine::UI_ClosedSettings );
            } else {
                SettingsVisible = false;
            }
        }
        SetWrappedItemTooltip( Tr(
            "Closes the F11 menu.",
            u8"Schlie\u00DFt das F11-Men\u00FC.",
            u8"Zamyka menu F11.",
            u8"\u0417\u0430\u043A\u0440\u044B\u0432\u0430\u0435\u0442 \u043C\u0435\u043D\u044E F11." ) );
        const float advancedPopupMaxHeight = std::max( 320.0f, std::round( framebufferHeight * 0.5f ) );
        const float advancedPopupMinWidth = std::min( 460.0f, std::max( 320.0f, framebufferWidth - 32.0f ) );
        const float advancedPopupMaxWidth = std::max( advancedPopupMinWidth, framebufferWidth - 32.0f );
        ImGui::SetNextWindowSize(
            ImVec2( std::min( 480.0f, advancedPopupMaxWidth ), advancedPopupMaxHeight ),
            ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints(
            ImVec2( advancedPopupMinWidth, advancedPopupMaxHeight ),
            ImVec2( advancedPopupMaxWidth, advancedPopupMaxHeight ) );
        if ( ImGui::BeginPopup( "##AdvancedPerformance" ) ) {
            const float advancedPopupCloseButtonSize = ImGui::GetFrameHeight();
            if ( ImGui::BeginTable( "##AdvancedPerformanceHeader", 2,
                ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
                ImGui::TableSetupColumn( "##AdvancedPerformanceHeaderOptions", ImGuiTableColumnFlags_WidthStretch );
                ImGui::TableSetupColumn( "##AdvancedPerformanceHeaderClose", ImGuiTableColumnFlags_WidthFixed,
                    advancedPopupCloseButtonSize );
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                const bool wasAdvancedEnabled = settings.AdvancedPerformanceOptions;
                if ( MenuCheckbox( Tr( "Enable advanced options", u8"Erweiterte Einstellungen aktivieren", u8"W\u0142\u0105cz opcje zaawansowane", u8"\u0412\u043A\u043B\u044E\u0447\u0438\u0442\u044C \u0434\u043E\u043F. \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438" ),
                    &settings.AdvancedPerformanceOptions )
                    && wasAdvancedEnabled && !settings.AdvancedPerformanceOptions ) {
                    ResetAllAdvancedOverridesToCurrentProfile( settings );
                    if ( settings.EnablePointlightShadows == GothicRendererSettings::EPointLightShadowMode::PLS_DISABLED
                        && Engine::GAPI ) {
                        Engine::GAPI->ReleasePointlightShadowResources();
                    }
                }
                SetWrappedItemTooltip( Tr(
                    "Enables extra options; turning it off restores the profile values.",
                    u8"Aktiviert Zusatzoptionen; beim Ausschalten gelten wieder die Profilwerte.",
                    u8"W\u0142\u0105cza dodatkowe opcje; ich wy\u0142\u0105czenie przywraca profil.",
                    u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0434\u043E\u043F. \u043E\u043F\u0446\u0438\u0438; \u043E\u0442\u043A\u043B\u044E\u0447\u0435\u043D\u0438\u0435 \u0432\u043E\u0437\u0432\u0440\u0430\u0449\u0430\u0435\u0442 \u043F\u0440\u043E\u0444\u0438\u043B\u044C." ) );
                ImGui::TableSetColumnIndex( 1 );
                if ( ImGui::Button( "X", ImVec2( advancedPopupCloseButtonSize, 0.0f ) ) ) {
                    ImGui::CloseCurrentPopup();
                }
                SetWrappedItemTooltip( Tr(
                    "Closes the Advanced menu.",
                    u8"Schlie\u00DFt das Men\u00FC f\u00FCr erweiterte Einstellungen.",
                    u8"Zamyka menu zaawansowane.",
                    u8"\u0417\u0430\u043A\u0440\u044B\u0432\u0430\u0435\u0442 \u0434\u043E\u043F\u043E\u043B\u043D\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0435 \u043C\u0435\u043D\u044E." ) );
                ImGui::EndTable();
            }
            ImGui::Separator();
            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedPerformanceScroll", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar ) ) {
            // Keep every advanced setting on a balanced two-column grid.
            const ImGuiTableFlags advancedTableFlags =
                ImGuiTableFlags_SizingStretchProp
                | ImGuiTableFlags_BordersInnerV
                | ImGuiTableFlags_RowBg
                | ImGuiTableFlags_NoSavedSettings;
            auto beginAdvancedTable = [&]( const char* id ) {
                if ( !ImGui::BeginTable( id, 2, advancedTableFlags ) ) {
                    return false;
                }
                ImGui::TableSetupColumn( "##AdvancedLabel", ImGuiTableColumnFlags_WidthStretch, 1.0f );
                ImGui::TableSetupColumn( "##AdvancedControl", ImGuiTableColumnFlags_WidthStretch, 1.0f );
                return true;
            };
            auto advancedRow = [&]( const char* label ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( label );
                ImGui::TableSetColumnIndex( 1 );
                ImGui::SetNextItemWidth( -1.0f );
            };

            ImGui::BeginDisabled( !settings.AdvancedPerformanceOptions );
            if ( beginAdvancedTable( "##AdvancedAdditionalEffects" ) ) {
            advancedRow( Tr( "Window Transparency", u8"Fenstertransparenz", u8"Przezroczysto\u015B\u0107 okien", u8"\u041F\u0440\u043E\u0437\u0440\u0430\u0447\u043D\u043E\u0441\u0442\u044C \u043E\u043A\u043E\u043D" ) );
            MenuCheckbox( "##AdvancedCityWindowTransparency", &settings.AdvancedCityWindowTransparency );
            SetWrappedItemTooltip( Tr(
                "Makes selected city windows transparent.",
                u8"Macht ausgew\u00E4hlte Stadtfenster durchsichtig.",
                u8"Sprawia, \u017Ce wybrane okna w mie\u015Bcie s\u0105 przezroczyste.",
                u8"\u0414\u0435\u043B\u0430\u0435\u0442 \u043E\u043A\u043D\u0430 \u0432 \u0433\u043E\u0440\u043E\u0434\u0435 \u043F\u0440\u043E\u0437\u0440\u0430\u0447\u043D\u044B\u043C\u0438." ) );

            advancedRow( Tr( "Backlit Vegetation", u8"Gegenlicht-Vegetation", u8"Pod\u015Bwietlenie ro\u015Blin", u8"\u041F\u043E\u0434\u0441\u0432\u0435\u0442\u043A\u0430 \u0440\u0430\u0441\u0442\u0435\u043D\u0438\u0439" ) );
            MenuCheckbox( "##AdvancedBacklitVegetation", &settings.AdvancedBacklitVegetation );
            SetWrappedItemTooltip( Tr(
                "Highlights vegetation in backlight.",
                u8"Betont Vegetation im Gegenlicht.",
                u8"Pod\u015Bwietla ro\u015Blinno\u015B\u0107 pod \u015Bwiat\u0142o.",
                u8"\u041F\u043E\u0434\u0447\u0451\u0440\u043A\u0438\u0432\u0430\u0435\u0442 \u0440\u0430\u0441\u0442\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u043D\u0430 \u043F\u0440\u043E\u0441\u0432\u0435\u0442." ) );

            advancedRow( Tr( "Vegetation Interaction", u8"Vegetationsreaktion", u8"Reakcja ro\u015Blin", u8"\u0420\u0435\u0430\u043A\u0446\u0438\u044F \u0440\u0430\u0441\u0442\u0435\u043D\u0438\u0439" ) );
            MenuCheckbox( "##AdvancedVegetationPush", &settings.HeroAffectsObjects );
            SetWrappedItemTooltip( Tr(
                "Makes nearby vegetation react to passing characters.",
                u8"L\u00E4sst Pflanzen in der N\u00E4he auf vorbeigehende Figuren reagieren.",
                u8"Sprawia, \u017Ce pobliskie ro\u015Bliny reaguj\u0105 na ruch postaci.",
                u8"\u0420\u0430\u0441\u0442\u0435\u043D\u0438\u044F \u0440\u0435\u0430\u0433\u0438\u0440\u0443\u044E\u0442 \u043D\u0430 \u043F\u0440\u043E\u0445\u043E\u0434\u044F\u0449\u0438\u0445 \u043F\u0435\u0440\u0441\u043E\u043D\u0430\u0436\u0435\u0439." ) );

            advancedRow( Tr( "Footsteps", u8"Fu\u00DFspuren", u8"\u015Alady st\u00F3p", u8"\u0421\u043B\u0435\u0434\u044B" ) );
            MenuCheckbox( "##AdvancedFootsteps", &settings.EnableFootsteps );
            SetWrappedItemTooltip( Tr(
                "Shows dynamic footprints from characters and creatures on soft ground.",
                u8"Zeigt dynamische Fu\u00DFspuren von Charakteren und Kreaturen auf weichem Untergrund an.",
                u8"Wy\u015Bwietla dynamiczne \u015Blady st\u00F3p postaci i stworze\u0144 na mi\u0119kkim pod\u0142o\u017Cu.",
                u8"\u041E\u0442\u043E\u0431\u0440\u0430\u0436\u0430\u0435\u0442 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u0441\u043B\u0435\u0434\u044B \u043F\u0435\u0440\u0441\u043E\u043D\u0430\u0436\u0435\u0439 \u0438 \u0441\u0443\u0449\u0435\u0441\u0442\u0432 \u043D\u0430 \u043C\u044F\u0433\u043A\u043E\u0439 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0438." ) );

            ImGui::EndTable();
            }

            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedWeatherSection", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_Borders | ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) ) {
            ImGui::SeparatorText( Tr( "Weather System", u8"Wettersystem", u8"System pogody", u8"\u0421\u0438\u0441\u0442\u0435\u043C\u0430 \u043F\u043E\u0433\u043E\u0434\u044B" ) );
            if ( beginAdvancedTable( "##AdvancedWeatherSettings" ) ) {
            const std::array<std::pair<const char*, GothicRendererSettings::E_PrecipitationMode>, 3> precipModes = {{
                { Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ), GothicRendererSettings::PRECIP_OFF },
                { Tr( "Normal", u8"Normal", u8"Normalny", u8"\u041E\u0431\u044B\u0447\u043D\u044B\u0439" ), GothicRendererSettings::PRECIP_NORMAL },
                { Tr( "Winter", u8"Winter", u8"Zima", u8"\u0417\u0438\u043C\u0430" ), GothicRendererSettings::PRECIP_WINTER }
            }};
            settings.PrecipitationMode = GothicRendererSettings::PrecipitationModeOrDefault(
                static_cast<int>(settings.PrecipitationMode) );
            advancedRow( Tr( "Precipitation", u8"Niederschlag", u8"Opady", u8"\u041E\u0441\u0430\u0434\u043A\u0438" ) );
            if ( ImComboBox( "##AdvancedWeatherPrecipitation", precipModes, &settings.PrecipitationMode ) ) {
                ImGui::EndCombo();
            }
            settings.EnableRain = (settings.PrecipitationMode != GothicRendererSettings::PRECIP_OFF);
            if ( settings.PrecipitationMode != GothicRendererSettings::PRECIP_WINTER
                && settings.WeatherSnowCoverMode == GothicRendererSettings::SNOW_COVER_PERMANENT ) {
                settings.WeatherSnowCoverMode = GothicRendererSettings::SNOW_COVER_ON;
            }
            SetWrappedItemTooltip( Tr(
                "Selects the precipitation mode.",
                u8"W\u00E4hlt den Niederschlagsmodus.",
                u8"Wybiera tryb opad\u00F3w.",
                u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u0440\u0435\u0436\u0438\u043C \u043E\u0441\u0430\u0434\u043A\u043E\u0432." ) );

            advancedRow( Tr( "Dynamic Clouds", u8"Dynamische Wolken", u8"Dynamiczne chmury", u8"\u0414\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u043E\u0431\u043B\u0430\u043A\u0430" ) );
            MenuCheckbox( "##AdvancedWeatherLowClouds", &settings.EnableDynamicClouds );
            SetWrappedItemTooltip( Tr(
                "Enables dynamic volumetric clouds.",
                u8"Aktiviert dynamische volumetrische Wolken.",
                u8"W\u0142\u0105cza dynamiczne wolumetryczne chmury.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u043E\u0431\u044A\u0435\u043C\u043D\u044B\u0435 \u043E\u0431\u043B\u0430\u043A\u0430." ) );

            advancedRow( Tr( "Rain Puddles", u8"Regenpf\u00FCtzen", u8"Ka\u0142u\u017Ce deszczowe", u8"\u041B\u0443\u0436\u0438 \u043E\u0442 \u0434\u043E\u0436\u0434\u044F" ) );
            MenuCheckbox( "##AdvancedWeatherPuddles", &settings.RainPuddles );
            SetWrappedItemTooltip( Tr(
                "Forms procedural puddles on ground surfaces during rain.",
                u8"Erzeugt bei Regen prozedurale Pf\u00FCtzen auf dem Boden.",
                u8"Tworzy proceduralne ka\u0142u\u017Ce na powierzchniach podczas deszczu.",
                u8"\u0421\u043E\u0437\u0434\u0430\u0451\u0442 \u043B\u0443\u0436\u0438 \u043D\u0430 \u0437\u0435\u043C\u043B\u0435 \u0432\u043E \u0432\u0440\u0435\u043C\u044F \u0434\u043E\u0436\u0434\u044F." ) );

            advancedRow( Tr( "Wet Surface Reflections", u8"Nasse Spiegelungen", u8"Mokre odbicia", u8"\u041C\u043E\u043A\u0440\u044B\u0435 \u043E\u0442\u0440\u0430\u0436\u0435\u043D\u0438\u044F" ) );
            MenuCheckbox( "##AdvancedWeatherWetReflections", &settings.WeatherWetReflections );
            SetWrappedItemTooltip( Tr(
                "Enables general wet ground and surface screen-space reflections during rain and snowmelt.",
                u8"Aktiviert allgemeine nasse Boden- und Oberfl\u00E4chenspiegelungen bei Regen und Schneeschmelze.",
                u8"W\u0142\u0105cza og\u00F3lne mokre odbicia na pod\u0142o\u017Cu podczas deszczu i odwil\u017Cy.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u043E\u0442\u0440\u0430\u0436\u0435\u043D\u0438\u044F \u043D\u0430 \u043C\u043E\u043A\u0440\u044B\u0445 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u044F\u0445 \u043F\u0440\u0438 \u0434\u043E\u0436\u0434\u0435 \u0438 \u0442\u0430\u044F\u043D\u0438\u0438." ) );

            const std::array<std::pair<const char*, GothicRendererSettings::E_SnowCoverMode>, 3> snowCoverModes = {{
                { Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ), GothicRendererSettings::SNOW_COVER_OFF },
                { Tr( "Dynamic", u8"Dynamisch", u8"Dynamiczna", u8"\u0414\u0438\u043D\u0430\u043C\u0438\u0447\u043D\u043E" ), GothicRendererSettings::SNOW_COVER_ON },
                { Tr( "Permanent", u8"Dauerhaft", u8"Sta\u0142a", u8"\u041F\u043E\u0441\u0442\u043E\u044F\u043D\u043D\u043E" ), GothicRendererSettings::SNOW_COVER_PERMANENT }
            }};
            settings.WeatherSnowCoverMode = GothicRendererSettings::SnowCoverModeOrDefault(
                static_cast<int>(settings.WeatherSnowCoverMode) );
            advancedRow( Tr( "Snow Cover", u8"Schneedecke", u8"Pokrywa \u015Bnie\u017Cna", u8"\u0421\u043D\u0435\u0436\u043D\u044B\u0439 \u043F\u043E\u043A\u0440\u043E\u0432" ) );
            if ( ImComboBox( "##AdvancedWeatherSnowCover", snowCoverModes, &settings.WeatherSnowCoverMode ) ) {
                ImGui::EndCombo();
            }
            if ( settings.WeatherSnowCoverMode == GothicRendererSettings::SNOW_COVER_PERMANENT ) {
                settings.PrecipitationMode = GothicRendererSettings::PRECIP_WINTER;
                settings.EnableRain = true;
            }
            SetWrappedItemTooltip( Tr(
                "Controls dynamic snow cover on terrain, vegetation, and NPCs.",
                u8"Steuert die Schneedecke auf Boden, Vegetation und NPCs.",
                u8"Steruje pokryw\u0105 \u015Bnie\u017Cn\u0105 na terenie, ro\u015Blinno\u015Bci i NPC.",
                u8"\u0423\u043F\u0440\u0430\u0432\u043B\u044F\u0435\u0442 \u0441\u043D\u0435\u0436\u043D\u044B\u043C \u043F\u043E\u043A\u0440\u043E\u0432\u043E\u043C \u043D\u0430 \u043B\u0430\u043D\u0434\u0448\u0430\u0444\u0442\u0435, \u0440\u0430\u0441\u0442\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0441\u0442\u0438 \u0438 NPC." ) );

            ImGui::EndTable();
            }
            }
            ImGui::EndChild();

            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedCSMSection", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_Borders | ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) ) {
            ImGui::SeparatorText( Tr( "World Shadows", u8"Weltschatten", u8"Cienie \u015Bwiata", u8"\u0422\u0435\u043D\u0438 \u043C\u0438\u0440\u0430" ) );
            if ( beginAdvancedTable( "##AdvancedCSMSettings" ) ) {
            bool csmShadowsEnabled = settings.EnableShadows;
            advancedRow( Tr( "Enabled", u8"Aktiv", u8"W\u0142\u0105czone", u8"\u0412\u043A\u043B\u044E\u0447\u0435\u043D\u043E" ) );
            if ( MenuCheckbox( "##AdvancedCSMEnabled", &csmShadowsEnabled ) ) {
                settings.EnableShadows = csmShadowsEnabled;
            }
            SetWrappedItemTooltip( Tr(
                "Enables world shadows independently of pointlight shadows.",
                u8"Aktiviert Weltschatten unabh\u00E4ngig von Punktlichtschatten.",
                u8"W\u0142\u0105cza cienie \u015Bwiata niezale\u017Cnie od cieni punktowych.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0442\u0435\u043D\u0438 \u043C\u0438\u0440\u0430 \u043D\u0435\u0437\u0430\u0432\u0438\u0441\u0438\u043C\u043E \u043E\u0442 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0445." ) );

            ImGui::BeginDisabled( !csmShadowsEnabled );

            const std::array<std::pair<const char*, int>, 5> csmResolutions = {{
                { "512", 512 }, { "1024", 1024 }, { "2048", 2048 },
                { "4096", 4096 }, { "8192", 8192 },
            }};
            settings.ShadowMapSize = GothicRendererSettings::SnapCSMShadowMapSize( settings.ShadowMapSize );
            advancedRow( Tr( "Resolution", u8"Aufl\u00F6sung", u8"Rozdzielczo\u015B\u0107", u8"\u0420\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435" ) );
            if ( ImComboBoxC( "##AdvancedCSMResolution", csmResolutions, &settings.ShadowMapSize, []{} ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Higher resolution sharpens world shadows but uses more video memory.",
                u8"H\u00F6here Aufl\u00F6sung sch\u00E4rft Weltschatten, ben\u00F6tigt aber mehr Videospeicher.",
                u8"Wy\u017Csza rozdzielczo\u015B\u0107 wyostrza cienie \u015Bwiata, lecz zu\u017Cywa wi\u0119cej VRAM.",
                u8"\u0411\u043E\u043B\u044C\u0448\u0435\u0435 \u0440\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435 \u0447\u0451\u0442\u0447\u0435, \u043D\u043E \u0442\u0440\u0435\u0431\u0443\u0435\u0442 \u0431\u043E\u043B\u044C\u0448\u0435 \u0432\u0438\u0434\u0435\u043E\u043F\u0430\u043C\u044F\u0442\u0438." ) );

            const bool pcssAvailable = !FeatureLevel10Compatibility
                && !settings.DebugSettings.FeatureSet.UseShadowAtlas;
            if ( !pcssAvailable
                && settings.CSMShadowKernel == GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCSS ) {
                settings.CSMShadowKernel = GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
            }
            std::vector<std::pair<const char*, GothicRendererSettings::E_ShadowKernelQuality>> csmFilters = {{
                { Tr( "PCF", u8"PCF", u8"PCF", u8"PCF" ), GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM },
            }};
            if ( pcssAvailable ) {
                csmFilters.emplace_back( Tr( "PCSS", u8"PCSS", u8"PCSS", u8"PCSS" ), GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCSS );
            }
            advancedRow( Tr( "Filter", u8"Filter", u8"Filtr", u8"\u0424\u0438\u043B\u044C\u0442\u0440" ) );
            if ( ImComboBoxC( "##AdvancedCSMFilter", csmFilters, &settings.CSMShadowKernel, []{} ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Chooses the world-shadow filter.",
                u8"W\u00E4hlt den Filter f\u00FCr Weltschatten.",
                u8"Wybiera filtr cieni \u015Bwiata.",
                u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u0444\u0438\u043B\u044C\u0442\u0440 \u0442\u0435\u043D\u0435\u0439 \u043C\u0438\u0440\u0430." ) );

            // The renderer uses the full four-cascade layout whenever CSM is
            // enabled. Keep the legacy setting field normalized as well, but
            // deliberately do not expose a redundant cascade-count control.
            const int fixedCsmCascades = settings.GetStoredShadowCascadeCount();
            settings.NumShadowCascades = fixedCsmCascades;

            advancedRow( Tr( "Softness", u8"Weichheit", u8"Mi\u0119kko\u015B\u0107", u8"\u041C\u044F\u0433\u043A\u043E\u0441\u0442\u044C" ) );
            char csmSoftnessText[16] = {};
            std::snprintf( csmSoftnessText, sizeof( csmSoftnessText ), "%.1f", settings.ShadowSoftness );
            SliderNormalizedUiStrength( "##AdvancedCSMShadowSoftness", &settings.ShadowSoftness, false, csmSoftnessText );
            SetWrappedItemTooltip( Tr(
                "Softens world-shadow edges.",
                u8"Macht die Kanten von Weltschatten weicher.",
                u8"Zmi\u0119kcza kraw\u0119dzie cieni \u015Bwiata.",
                u8"\u0421\u043C\u044F\u0433\u0447\u0430\u0435\u0442 \u043A\u0440\u0430\u044F \u0442\u0435\u043D\u0435\u0439 \u043C\u0438\u0440\u0430." ) );

            settings.WorldShadowRangeScale = std::clamp( settings.WorldShadowRangeScale, 0.5f, 2.0f );
            advancedRow( Tr( "Range", u8"Reichweite", u8"Zasi\u0119g", u8"\u0414\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C" ) );
            ModernSliderFloat( "##AdvancedCSMShadowRange", &settings.WorldShadowRangeScale, 0.5f, 2.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp );
            SetWrappedItemTooltip( Tr(
                "Sets how far world shadows remain visible.",
                u8"Legt fest, wie weit Weltschatten sichtbar bleiben.",
                u8"Okre\u015Bla odleg\u0142o\u015B\u0107 rysowania cieni \u015Bwiata.",
                u8"\u0417\u0430\u0434\u0430\u0451\u0442 \u0434\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u0442\u0435\u043D\u0435\u0439 \u043C\u0438\u0440\u0430." ) );

            ImGui::EndDisabled();

            ImGui::EndTable();
            }
            }
            ImGui::EndChild();

            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedPointlightSection", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_Borders | ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) ) {
            ImGui::SeparatorText( Tr( "Pointlight Shadows", u8"Punktlichtschatten", u8"Cienie punktowe", u8"\u0422\u043E\u0447\u0435\u0447\u043D\u044B\u0435 \u0442\u0435\u043D\u0438" ) );
            if ( beginAdvancedTable( "##AdvancedPointlightSettings" ) ) {
            // Pointlight shadows use one public on/off switch. With shadows
            // enabled, the Dynamic shadows option below selects the static or
            // animated-caster path.
            bool pointlightShadowsEnabled = settings.EnablePointlightShadows
                != GothicRendererSettings::EPointLightShadowMode::PLS_DISABLED;
            if ( pointlightShadowsEnabled ) {
                settings.EnablePointlightShadows = settings.EnablePointlightDynamicCasters
                    ? GothicRendererSettings::EPointLightShadowMode::PLS_UPDATE_DYNAMIC
                    : GothicRendererSettings::EPointLightShadowMode::PLS_STATIC_ONLY;
            }
            advancedRow( Tr( "Enabled", u8"Aktiv", u8"W\u0142\u0105czone", u8"\u0412\u043A\u043B\u044E\u0447\u0435\u043D\u043E" ) );
            if ( MenuCheckbox( "##AdvancedPointlightEnabled", &pointlightShadowsEnabled ) ) {
                settings.EnablePointlightShadows = pointlightShadowsEnabled
                    ? ( settings.EnablePointlightDynamicCasters
                        ? GothicRendererSettings::EPointLightShadowMode::PLS_UPDATE_DYNAMIC
                        : GothicRendererSettings::EPointLightShadowMode::PLS_STATIC_ONLY )
                    : GothicRendererSettings::EPointLightShadowMode::PLS_DISABLED;
                if ( !pointlightShadowsEnabled && Engine::GAPI ) {
                    Engine::GAPI->ReleasePointlightShadowResources();
                }
            }
            SetWrappedItemTooltip( Tr(
                "Enables pointlight shadows. Dynamic shadows can be enabled below.",
                u8"Aktiviert Punktlichtschatten. Dynamische Schatten k\u00F6nnen darunter aktiviert werden.",
                u8"W\u0142\u0105cza cienie punktowe. Dynamiczne cienie mo\u017Cna w\u0142\u0105czy\u0107 poni\u017Cej.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0435 \u0442\u0435\u043D\u0438. \u041D\u0438\u0436\u0435 \u043C\u043E\u0436\u043D\u043E \u0432\u043A\u043B\u044E\u0447\u0438\u0442\u044C \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435." ) );

            ImGui::BeginDisabled( !pointlightShadowsEnabled );

            const std::array<std::pair<const char*, int>, 3> pointlightResolutions = {{
                { "128", 128 }, { "256", 256 }, { "512", 512 },
            }};
            settings.PointlightShadowMapSize = GothicRendererSettings::SnapPointlightShadowMapSize( settings.PointlightShadowMapSize );
            advancedRow( Tr( "Resolution", u8"Aufl\u00F6sung", u8"Rozdzielczo\u015B\u0107", u8"\u0420\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435" ) );
            if ( ImComboBoxC( "##AdvancedPointlightResolution", pointlightResolutions, &settings.PointlightShadowMapSize, []{
                if ( Engine::GAPI ) {
                    Engine::GAPI->ReleasePointlightShadowResources();
                }
            } ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Higher resolution sharpens pointlight shadows but uses more video memory.",
                u8"H\u00F6here Aufl\u00F6sung sch\u00E4rft Punktlichtschatten, ben\u00F6tigt aber mehr Videospeicher.",
                u8"Wy\u017Csza rozdzielczo\u015B\u0107 wyostrza cienie punktowe, lecz zu\u017Cywa wi\u0119cej VRAM.",
                u8"\u0411\u043E\u043B\u044C\u0448\u0435\u0435 \u0440\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435 \u0447\u0451\u0442\u0447\u0435, \u043D\u043E \u0442\u0440\u0435\u0431\u0443\u0435\u0442 \u0431\u043E\u043B\u044C\u0448\u0435 \u0432\u0438\u0434\u0435\u043E\u043F\u0430\u043C\u044F\u0442\u0438." ) );

            const std::array<std::pair<const char*, GothicRendererSettings::E_ShadowKernelQuality>, 2> pointlightFilters = {{
                { Tr( "PCF", u8"PCF", u8"PCF", u8"PCF" ), GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW },
                { Tr( "PCSS", u8"PCSS", u8"PCSS", u8"PCSS" ), GothicRendererSettings::E_ShadowKernelQuality::SHADOW_KERNEL_PCSS },
            }};
            advancedRow( Tr( "Filter", u8"Filter", u8"Filtr", u8"\u0424\u0438\u043B\u044C\u0442\u0440" ) );
            if ( ImComboBoxC( "##AdvancedPointlightFilter", pointlightFilters, &settings.PointlightShadowKernel, []{} ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Chooses the pointlight-shadow filter.",
                u8"W\u00E4hlt den Filter f\u00FCr Punktlichtschatten.",
                u8"Wybiera filtr cieni punktowych.",
                u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u0444\u0438\u043B\u044C\u0442\u0440 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0445 \u0442\u0435\u043D\u0435\u0439." ) );

            advancedRow( Tr( "Softness", u8"Weichheit", u8"Mi\u0119kko\u015B\u0107", u8"\u041C\u044F\u0433\u043A\u043E\u0441\u0442\u044C" ) );
            char pointlightSoftnessText[16] = {};
            std::snprintf( pointlightSoftnessText, sizeof( pointlightSoftnessText ), "%.1f", settings.PointlightShadowSoftness );
            SliderNormalizedUiStrength( "##AdvancedPointlightShadowSoftness", &settings.PointlightShadowSoftness, false, pointlightSoftnessText );
            SetWrappedItemTooltip( Tr(
                "Softens shadows cast by point lights.",
                u8"Macht die Schatten von Punktlichtern weicher.",
                u8"Zmi\u0119kcza cienie rzucane przez \u015Bwiat\u0142a punktowe.",
                u8"\u0421\u043C\u044F\u0433\u0447\u0430\u0435\u0442 \u0442\u0435\u043D\u0438 \u043E\u0442 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0445 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A\u043E\u0432." ) );

            advancedRow( Tr( "Dynamic Shadows", u8"Dynamische Schatten", u8"Cienie dynamiczne", u8"\u0414\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u0442\u0435\u043D\u0438" ) );
            if ( MenuCheckbox( "##AdvancedDynamicPointlightShadows", &settings.EnablePointlightDynamicCasters ) ) {
                settings.EnablePointlightShadows = settings.EnablePointlightDynamicCasters
                    ? GothicRendererSettings::EPointLightShadowMode::PLS_UPDATE_DYNAMIC
                    : GothicRendererSettings::EPointLightShadowMode::PLS_STATIC_ONLY;
            }
            SetWrappedItemTooltip( Tr(
                "Enables dynamic pointlight shadows for moving figures.",
                u8"Aktiviert dynamische Punktlichtschatten f\u00FCr bewegte Figuren.",
                u8"W\u0142\u0105cza dynamiczne cienie punktowe dla postaci.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0435 \u0442\u0435\u043D\u0438 \u0434\u043B\u044F \u043F\u0435\u0440\u0441\u043E\u043D\u0430\u0436\u0435\u0439." ) );

            ImGui::EndDisabled();

            ImGui::EndTable();
            }
            }
            ImGui::EndChild();

            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedXeGTAOSection", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_Borders | ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) ) {
            ImGui::SeparatorText( Tr( "Ambient Occlusion", u8"Umgebungsverdeckung", u8"Okluzja otoczenia", u8"\u0417\u0430\u0442\u0435\u043D\u0435\u043D\u0438\u0435 (AO)" ) );

            const bool xegtaoAvailable = !FeatureLevel10Compatibility
                && settings.AoMode == AOMode::AO_XEGTAO;
            ImGui::BeginDisabled( !xegtaoAvailable );
            if ( beginAdvancedTable( "##AdvancedXeGTAOSettings" ) ) {

            const std::array<std::pair<const char*, int>, 4> xegtaoQualityOptions = {{
                { Tr( "Low", u8"Niedrig", u8"Niska", u8"\u041D\u0438\u0437\u043A\u043E\u0435" ), 0 },
                { Tr( "Medium", u8"Mittel", u8"\u015Arednia", u8"\u0421\u0440\u0435\u0434\u043D\u0435\u0435" ), 1 },
                { Tr( "High", u8"Hoch", u8"Wysoka", u8"\u0412\u044B\u0441\u043E\u043A\u043E\u0435" ), 2 },
                { Tr( "Ultra", u8"Ultra", u8"Ultra", u8"\u0423\u043B\u044C\u0442\u0440\u0430" ), 3 },
            }};
            settings.XegtaoSettings.QualityLevel = std::clamp( settings.XegtaoSettings.QualityLevel, 0, 3 );
            advancedRow( Tr( "Quality", u8"Qualit\u00E4t", u8"Jako\u015B\u0107", u8"\u041A\u0430\u0447\u0435\u0441\u0442\u0432\u043E" ) );
            if ( ImComboBoxC( "##AdvancedXeGTAOQuality", xegtaoQualityOptions, &settings.XegtaoSettings.QualityLevel, []{} ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Higher quality produces cleaner ambient occlusion but costs performance.",
                u8"H\u00F6here Qualit\u00E4t erzeugt sauberere Umgebungsverdeckung, kostet aber Leistung.",
                u8"Wy\u017Csza jako\u015B\u0107 daje czystsze zacienienie, lecz obni\u017Ca wydajno\u015B\u0107.",
                u8"\u0411\u043E\u043B\u044C\u0448\u0435\u0435 \u043A\u0430\u0447\u0435\u0441\u0442\u0432\u043E \u0447\u0438\u0449\u0435, \u043D\u043E \u0441\u043D\u0438\u0436\u0430\u0435\u0442 \u043F\u0440\u043E\u0438\u0437\u0432\u043E\u0434\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0441\u0442\u044C." ) );

            const std::array<std::pair<const char*, int>, 3> xegtaoDenoiseOptions = {{
                { Tr( "Light", u8"Leicht", u8"Lekkie", u8"\u0421\u043B\u0430\u0431\u043E\u0435" ), 1 },
                { Tr( "Medium", u8"Mittel", u8"\u015Arednie", u8"\u0421\u0440\u0435\u0434\u043D\u0435\u0435" ), 2 },
                { Tr( "Strong", u8"Stark", u8"Mocne", u8"\u0421\u0438\u043B\u044C\u043D\u043E\u0435" ), 3 },
            }};
            settings.XegtaoSettings.DenoisePasses = std::clamp( settings.XegtaoSettings.DenoisePasses, 1, 3 );
            advancedRow( Tr( "Smoothing", u8"Gl\u00E4ttung", u8"Wyg\u0142adzanie", u8"\u0421\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u043D\u0438\u0435" ) );
            if ( ImComboBoxC( "##AdvancedXeGTAODenoise", xegtaoDenoiseOptions, &settings.XegtaoSettings.DenoisePasses, []{} ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Smooths grain in contact shading; stronger smoothing costs performance.",
                u8"Gl\u00E4ttet K\u00F6rnigkeit in der Umgebungsverdeckung; st\u00E4rkere Gl\u00E4ttung kostet Leistung.",
                u8"Wyg\u0142adza ziarnisto\u015B\u0107 okluzji otoczenia; mocniejsze wyg\u0142adzanie obni\u017Ca wydajno\u015B\u0107.",
                u8"\u0421\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u0435\u0442 \u0437\u0435\u0440\u043D\u0438\u0441\u0442\u043E\u0441\u0442\u044C \u0437\u0430\u0442\u0435\u043D\u0435\u043D\u0438\u044F; \u0441\u0438\u043B\u044C\u043D\u0435\u0435 \u0441\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u043D\u0438\u0435 \u0441\u043D\u0438\u0436\u0430\u0435\u0442 FPS." ) );

            settings.XegtaoSettings.Radius = std::clamp( settings.XegtaoSettings.Radius, 50.0f, 400.0f );
            advancedRow( Tr( "Radius", u8"Radius", u8"Promie\u0144", u8"\u0420\u0430\u0434\u0438\u0443\u0441" ) );
            ModernSliderFloat( "##AdvancedXeGTAORadius", &settings.XegtaoSettings.Radius, 50.0f, 400.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp );
            SetWrappedItemTooltip( Tr(
                "Sets how far Ambient Occlusion searches for nearby shading.",
                u8"Legt fest, wie weit die Umgebungsverdeckung nach nahen Kontaktstellen sucht.",
                u8"Okre\u015Bla promie\u0144 szukania obiekt\u00F3w dla cieniowania kontaktowego.",
                u8"\u0417\u0430\u0434\u0430\u0451\u0442 \u0440\u0430\u0434\u0438\u0443\u0441 \u043F\u043E\u0438\u0441\u043A\u0430 \u043A\u043E\u043D\u0442\u0430\u043A\u0442\u043D\u044B\u0445 \u0442\u0435\u043D\u0435\u0439 \u043E\u043A\u043A\u043B\u044E\u0437\u0438\u0438." ) );

            ImGui::EndTable();
            }
            ImGui::EndDisabled();
            }
            ImGui::EndChild();

            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 4.0f );

            if ( ImGui::BeginChild( "##AdvancedSurfaceDetailSection", ImVec2( 0.0f, 0.0f ),
                ImGuiChildFlags_Borders | ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) ) {
            ImGui::SeparatorText( Tr( "Surface Detail", u8"Oberfl\u00E4chendetail", u8"Detale powierzchni", u8"\u0420\u0435\u043B\u044C\u0435\u0444 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0435\u0439" ) );
            if ( beginAdvancedTable( "##AdvancedSurfaceDetailSettings" ) ) {
            const bool hasNormalmapsAdv = !Engine::GAPI || Engine::GAPI->HasAvailableNormalmaps();
            ImGui::BeginDisabled( !hasNormalmapsAdv );
            const bool prevAllowNormalmapsAdv = settings.AllowNormalmaps;
            bool uiAdvAllowNormalmaps = false;
            float uiAdvNormalmapStrength = 0.0f;
            bool uiAdvDispEnabled = false;
            float uiAdvDispStrength = 0.0f;
            settings.AdvancedNormalmapStrength = std::clamp( settings.AdvancedNormalmapStrength, 0.0f, 2.0f );
            advancedRow( Tr( "Normalmap Strength", u8"Normalmap-St\u00E4rke", u8"Si\u0142a normalmap", u8"\u0421\u0438\u043B\u0430 \u043D\u043E\u0440\u043C\u0430\u043B\u0435\u0439" ) );
            if ( CoupledStrengthSlider( "##AdvancedNormalmapStrength", "AdvancedNormalmapStrength",
                    hasNormalmapsAdv ? &settings.AllowNormalmaps : &uiAdvAllowNormalmaps,
                    hasNormalmapsAdv ? &settings.AdvancedNormalmapStrength : &uiAdvNormalmapStrength ) && hasNormalmapsAdv ) {
                settings.EnableParallaxOcclusionMapping = settings.AllowNormalmaps;
                if ( settings.AllowNormalmaps && settings.SurfaceDetailStrength <= 0.0f ) {
                    settings.SurfaceDetailStrength = 1.0f;
                }
                if ( !prevAllowNormalmapsAdv && settings.AllowNormalmaps && Engine::GAPI ) {
                    Engine::GAPI->ReloadSurfaceDetailMaps();
                }
            }
            SetWrappedItemTooltip( Tr(
                "Adjusts normalmap intensity relative to the Surface Detail slider.",
                u8"Passt die Normalmap-St\u00E4rke relativ zum Regler f\u00FCr Oberfl\u00E4chendetail an.",
                u8"Reguluje si\u0142\u0119 normalmap wzgl\u0119dem suwaka detali powierzchni.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u043D\u043E\u0440\u043C\u0430\u043B\u0435\u0439 \u043E\u0442\u043D\u043E\u0441\u0438\u0442\u0435\u043B\u044C\u043D\u043E \u0440\u0435\u043B\u044C\u0435\u0444\u0430 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0435\u0439." ) );

            ImGui::BeginDisabled( !hasNormalmapsAdv || !settings.AllowNormalmaps );
            const std::array<std::pair<const char*, GothicRendererSettings::E_NormalmapConvention>, 2> normalmapFormats = {{
                { "DirectX", GothicRendererSettings::NORMALMAP_DIRECTX },
                { "OpenGL", GothicRendererSettings::NORMALMAP_OPENGL }
            }};
            settings.NormalmapConvention = GothicRendererSettings::NormalmapConventionOrDefault(
                static_cast<int>(settings.NormalmapConvention) );
            advancedRow( Tr( "Normalmap Format", u8"Normalmap-Format", u8"Format normalmap", u8"\u0424\u043E\u0440\u043C\u0430\u0442 \u043D\u043E\u0440\u043C\u0430\u043B\u0435\u0439" ) );
            if ( ImComboBox( "##AdvancedNormalmapFormat", normalmapFormats, &settings.NormalmapConvention ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Selects the green-channel convention: DirectX (Y-, default) or OpenGL (Y+).",
                u8"W\u00E4hlt die Gr\u00FCnkanal-Konvention: DirectX (Y-, Standard) oder OpenGL (Y+).",
                u8"Wybiera konwencj\u0119 kana\u0142u zielonego: DirectX (Y-, domy\u015Blnie) lub OpenGL (Y+).",
                u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u043D\u0430\u043F\u0440\u0430\u0432\u043B\u0435\u043D\u0438\u0435 Y: DirectX (Y-, \u043F\u043E \u0443\u043C\u043E\u043B\u0447\u0430\u043D\u0438\u044E) \u0438\u043B\u0438 OpenGL (Y+)." ) );

            const bool dispUiActive = hasNormalmapsAdv && settings.AllowNormalmaps;
            advancedRow( Tr( "Displacement Maps", u8"Displacementmaps", u8"Mapy przemieszcze\u0144", u8"\u041A\u0430\u0440\u0442\u044B \u0441\u043C\u0435\u0449\u0435\u043D\u0438\u044F" ) );
            CoupledStrengthCheckbox( "##AdvancedDisplacementMapsEnabled", "AdvancedDisplacementStrength",
                dispUiActive ? &settings.AdvancedDisplacementMapsEnabled : &uiAdvDispEnabled,
                dispUiActive ? &settings.AdvancedDisplacementStrength : &uiAdvDispStrength, 1.0f );
            SetWrappedItemTooltip( Tr(
                "Enables Parallax Occlusion Mapping for real 3D surface depth.",
                u8"Aktiviert Parallax Occlusion Mapping f\u00FCr r\u00E4umliche 3D-Oberfl\u00E4chentiefe.",
                u8"W\u0142\u0105cza Parallax Occlusion Mapping dla g\u0142\u0119bi 3D powierzchni.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 Parallax Occlusion Mapping \u0434\u043B\u044F \u043E\u0431\u044A\u0451\u043C\u043D\u043E\u0433\u043E \u0440\u0435\u043B\u044C\u0435\u0444\u0430." ) );

            settings.AdvancedDisplacementStrength = std::clamp( settings.AdvancedDisplacementStrength, 0.0f, 2.0f );
            advancedRow( Tr( "Displacement Strength", u8"Displacement-St\u00E4rke", u8"Si\u0142a przemieszcze\u0144", u8"\u0421\u0438\u043B\u0430 \u0441\u043C\u0435\u0449\u0435\u043D\u0438\u044F" ) );
            CoupledStrengthSlider( "##AdvancedDisplacementStrength", "AdvancedDisplacementStrength",
                dispUiActive ? &settings.AdvancedDisplacementMapsEnabled : &uiAdvDispEnabled,
                dispUiActive ? &settings.AdvancedDisplacementStrength : &uiAdvDispStrength );
            SetWrappedItemTooltip( Tr(
                "Adjusts displacement depth relative to the Surface Detail slider.",
                u8"Passt die Displacement-Tiefe relativ zum Regler f\u00FCr Oberfl\u00E4chendetail an.",
                u8"Reguluje g\u0142\u0119bi\u0119 przemieszcze\u0144 wzgl\u0119dem suwaka detali powierzchni.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0433\u043B\u0443\u0431\u0438\u043D\u0443 \u0441\u043C\u0435\u0449\u0435\u043D\u0438\u044F \u043E\u0442\u043D\u043E\u0441\u0438\u0442\u0435\u043B\u044C\u043D\u043E \u0440\u0435\u043B\u044C\u0435\u0444\u0430 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0435\u0439." ) );

            ImGui::BeginDisabled( !settings.AdvancedDisplacementMapsEnabled );
            const std::array<std::pair<const char*, GothicRendererSettings::E_DisplacementPolarity>, 2> displacementModes = {{
                { Tr( "Standard", u8"Standard", u8"Standardowy", u8"\u0421\u0442\u0430\u043D\u0434\u0430\u0440\u0442" ), GothicRendererSettings::DISPLACEMENT_STANDARD },
                { Tr( "Inverted", u8"Invertiert", u8"Odwr\u00F3cony", u8"\u0418\u043D\u0432\u0435\u0440\u0442\u0438\u0440\u043E\u0432\u0430\u043D\u043D\u044B\u0439" ), GothicRendererSettings::DISPLACEMENT_INVERTED }
            }};
            settings.DisplacementPolarity = GothicRendererSettings::DisplacementPolarityOrDefault(
                static_cast<int>(settings.DisplacementPolarity) );
            advancedRow( Tr( "Displacement Mode", u8"Displacement-Modus", u8"Tryb przemieszcze\u0144", u8"\u0420\u0435\u0436\u0438\u043C \u0441\u043C\u0435\u0449\u0435\u043D\u0438\u044F" ) );
            if ( ImComboBox( "##AdvancedDisplacementMode", displacementModes, &settings.DisplacementPolarity ) ) {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Standard: white is raised / black is recessed. Inverted: black is raised / white is recessed.",
                u8"Standard: Wei\u00DF ist erhaben / Schwarz ist vertieft. Invertiert: Schwarz ist erhaben / Wei\u00DF ist vertieft.",
                u8"Standardowy: bia\u0142y wypuk\u0142y / czarny wkl\u0119s\u0142y. Odwr\u00F3cony: czarny wypuk\u0142y / bia\u0142y wkl\u0119s\u0142y.",
                u8"\u0421\u0442\u0430\u043D\u0434\u0430\u0440\u0442: \u0431\u0435\u043B\u044B\u0439 \u0432\u044B\u0448\u0435 / \u0447\u0451\u0440\u043D\u044B\u0439 \u043D\u0438\u0436\u0435. \u0418\u043D\u0432\u0435\u0440\u0442.: \u0447\u0451\u0440\u043D\u044B\u0439 \u0432\u044B\u0448\u0435 / \u0431\u0435\u043B\u044B\u0439 \u043D\u0438\u0436\u0435." ) );
            ImGui::EndDisabled();

            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::EndTable();
            }
            }
            ImGui::EndChild();

            ImGui::EndDisabled();

            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
        ImGui::Separator();
        ImGui::Dummy( ImVec2( 0.0f, 2.0f ) );

        const float standardComboWidth = controlWidth;
        const float toggleWidth = GetMenuToggleWidth();
        const char* vsyncLabelText = Tr( "VSync", u8"VSync", u8"VSync", u8"VSync" );
        const float vsyncLabelWidth = std::round( ImGui::CalcTextSize( vsyncLabelText ).x + 2.0f );
        const float fpsLimitLabelWidth = std::max( 1.0f, buttonWidth.x - vsyncLabelWidth - toggleWidth * 2.0f - 14.0f );
        const char* aaLabelText = Tr( "Anti-Aliasing", u8"Kantengl\u00E4ttung", "Antyaliasing", u8"\u0421\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u043D\u0438\u0435" );
        const float compactAALabelWidth = std::min(
            std::round( ImGui::CalcTextSize( aaLabelText ).x + style.FramePadding.x * 2.0f + 2.0f ),
            std::round( buttonWidth.x * 0.56f ) );
        const float compactAAMethodWidth = buttonWidth.x - style.ItemSpacing.x - compactAALabelWidth;
        
        {
            ImDrawList* cardDrawList = ImGui::GetWindowDrawList();
            cardDrawList->ChannelsSplit( 2 );
            cardDrawList->ChannelsSetCurrent( 1 );
            ImGui::BeginGroup();
            ImGui::PushItemWidth( controlWidth );

            for (size_t i = 0; i < Resolutions.size(); ++i){
                if (Resolutions[i].first == CurrentResolution) {
                    ResolutionState = i;
                    break;
                }
            }
            ImText( Tr( "Resolution", u8"Aufl\u00F6sung", u8"Rozdzielczo\u015B\u0107", u8"\u0420\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435" ), buttonWidth ); ImGui::SameLine();
            const char* currentResName = ( !Resolutions.empty() && ResolutionState < Resolutions.size() )
                ? Resolutions[ResolutionState].second.c_str() : "";
            if ( !Resolutions.empty() && ImGui::BeginCombo( "##Resolution", currentResName ) ) {
                for ( size_t i = 0; i < Resolutions.size(); i++ ) {
                    bool isSelected = (ResolutionState == i);

                    if ( ImGui::Selectable( Resolutions[i].second.c_str(), isSelected ) ) {
                        Engine::GraphicsEngine->TriggerResize(Resolutions[i].first);
                    }

                    if ( isSelected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Changes the game's output resolution.",
                u8"\u00C4ndert die Ausgabeaufl\u00F6sung des Spiels.",
                u8"Zmienia rozdzielczo\u015B\u0107 obrazu w grze.",
                u8"\u0418\u0437\u043C\u0435\u043D\u044F\u0435\u0442 \u0440\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435 \u044D\u043A\u0440\u0430\u043D\u0430 \u0432 \u0438\u0433\u0440\u0435." ) );

            ImText( Tr( "Display Mode *", u8"Anzeigemodus *", u8"Tryb ekranu *", u8"\u0420\u0435\u0436\u0438\u043C \u044D\u043A\u0440\u0430\u043D\u0430 *" ), buttonWidth );
            SetWrappedItemTooltip( Tr(
                "Selects fullscreen or windowed mode. * Takes effect after restarting the game.",
                u8"W\u00E4hlt Vollbild oder Fenstermodus. * Wird erst nach einem Neustart des Spiels wirksam.",
                u8"Wybiera pe\u0142ny ekran lub tryb w oknie. * Wymaga restartu gry.",
                u8"\u0412\u044B\u0431\u043E\u0440 \u043F\u043E\u043B\u043D\u043E\u044D\u043A\u0440\u0430\u043D\u043D\u043E\u0433\u043E \u0438\u043B\u0438 \u043E\u043A\u043E\u043D\u043D\u043E\u0433\u043E \u0440\u0435\u0436\u0438\u043C\u0430. * \u0422\u0440\u0435\u0431\u0443\u0435\u0442\u0441\u044F \u043F\u0435\u0440\u0435\u0437\u0430\u043F\u0443\u0441\u043A." ) );
            ImGui::SameLine();

            auto displayModeState = settings.ChangeWindowPreset
                ? static_cast<WindowModes>(settings.ChangeWindowPreset)
                : InterpretWindowMode( settings );
            if ( displayModeState != WindowModes::WINDOW_MODE_WINDOWED ) {
                displayModeState = WindowModes::WINDOW_MODE_FULLSCREEN_BORDERLESS;
            }
            const std::array<std::tuple<const char*, WindowModes, const char*>, 2> DisplayEnums = {{
                { Tr( "Fullscreen", u8"Vollbild", u8"Pe\u0142ny ekran", u8"\u041F\u043E\u043B\u043D\u044B\u0439 \u044D\u043A\u0440\u0430\u043D" ), WindowModes::WINDOW_MODE_FULLSCREEN_BORDERLESS, nullptr },
                { Tr( "Windowed", u8"Fenstermodus", u8"W oknie", u8"\u0412 \u043E\u043A\u043D\u0435" ), WindowModes::WINDOW_MODE_WINDOWED, nullptr},
            }};

            if ( ImComboBoxCT( "##DisplayMode", DisplayEnums, &displayModeState, [&settings, &displayModeState] {
                // selected
                settings.ChangeWindowPreset = displayModeState;
                } ) ) {
                ImGui::EndCombo();
            }


            SetWrappedItemTooltip( Tr(
                "Selects fullscreen or windowed mode. * Takes effect after restarting the game.",
                u8"W\u00E4hlt Vollbild oder Fenstermodus. * Wird erst nach einem Neustart des Spiels wirksam.",
                u8"Wybiera pe\u0142ny ekran lub tryb w oknie. * Wymaga restartu gry.",
                u8"\u0412\u044B\u0431\u043E\u0440 \u043F\u043E\u043B\u043D\u043E\u044D\u043A\u0440\u0430\u043D\u043D\u043E\u0433\u043E \u0438\u043B\u0438 \u043E\u043A\u043E\u043D\u043D\u043E\u0433\u043E \u0440\u0435\u0436\u0438\u043C\u0430. * \u0422\u0440\u0435\u0431\u0443\u0435\u0442\u0441\u044F \u043F\u0435\u0440\u0435\u0437\u0430\u043F\u0443\u0441\u043A." ) );

            std::vector<std::tuple<const char*, GothicRendererSettings::E_AntiAliasingMode, const char*>> antiAliasing = {
                {Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ), GothicRendererSettings::E_AntiAliasingMode::AA_NONE, nullptr },
            };
            if ( !FeatureLevel10Compatibility ) {
                antiAliasing.emplace_back(
                    "SMAA",
                    GothicRendererSettings::E_AntiAliasingMode::AA_SMAA,
                    Tr( "Fast edge smoothing.",
                        u8"Schnelle Kantengl\u00E4ttung.",
                        u8"Szybkie wyg\u0142adzanie kraw\u0119dzi.",
                        u8"\u0411\u044B\u0441\u0442\u0440\u043E\u0435 \u0441\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u043D\u0438\u0435 \u043A\u0440\u0430\u0451\u0432." ) );
                antiAliasing.emplace_back(
                    "FSR 3",
                    GothicRendererSettings::E_AntiAliasingMode::AA_FSR3,
                    Tr( "Upscaling and anti-aliasing for higher performance.",
                        u8"Upscaling und Kantengl\u00E4ttung f\u00FCr mehr Leistung.",
                        u8"Skalowanie i wyg\u0142adzanie kraw\u0119dzi dla wi\u0119kszej wydajno\u015Bci.",
                        u8"\u041C\u0430\u0441\u0448\u0442\u0430\u0431\u0438\u0440\u043E\u0432\u0430\u043D\u0438\u0435 \u0438 \u0441\u0433\u043B\u0430\u0436\u0438\u0432\u0430\u043D\u0438\u0435 \u0434\u043B\u044F FPS." ) );
            }
            {
                ImGui::PushID( "AntiAliasingSettings" );
                auto selectedMode = FeatureLevel10Compatibility
                    ? GothicRendererSettings::E_AntiAliasingMode::AA_NONE
                    : settings.AntiAliasingMode;
                const bool wasFSRAntiAliasing = settings.AntiAliasingMode == GothicRendererSettings::E_AntiAliasingMode::AA_FSR3;
                ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 1.0f, style.FramePadding.y ) );
                ImText( aaLabelText, ImVec2( compactAALabelWidth, buttonWidth.y ) );
                ImGui::SameLine();
                ImGui::BeginDisabled( FeatureLevel10Compatibility );
                ImGui::SetNextItemWidth( compactAAMethodWidth );
                if ( ImComboBoxCT( "##AntiAliasing", antiAliasing, &selectedMode, [&selectedMode, &settings, wasFSRAntiAliasing] {
                    const bool selectsFSRAntiAliasing = selectedMode == GothicRendererSettings::E_AntiAliasingMode::AA_FSR3;
                    if ( wasFSRAntiAliasing && !selectsFSRAntiAliasing ) {
                        settings.ResolutionScalePercent = 100;
                    }
                    if ( selectedMode == GothicRendererSettings::E_AntiAliasingMode::AA_FSR3 ) {
                        settings.Upscaler = GothicRendererSettings::E_Upscaler::UPSCALER_FSR_3;
                    }
                    settings.AntiAliasingMode = selectedMode;
                    FixupSettings( settings );
                    ApplyAntiAliasingDependentSettings( settings );
                    } ) ) {
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
                SetWrappedItemTooltip( FeatureLevel10Compatibility
                    ? Tr(
                        "Requires Direct3D 11 (Feature Level 11.0).",
                        u8"Ben\u00F6tigt Direct3D 11 (Feature Level 11.0).",
                        u8"Wymaga Direct3D 11 (Feature Level 11.0).",
                        u8"\u0422\u0440\u0435\u0431\u0443\u0435\u0442\u0441\u044F Direct3D 11 (Feature Level 11.0)." )
                    : Tr(
                        "Smooths jagged edges in the final image.",
                        u8"Gl\u00E4ttet Treppenkanten im fertigen Bild.",
                        u8"Wyg\u0142adza postrz\u0119pione kraw\u0119dzie obiekt\u00F3w.",
                        u8"\u0423\u0441\u0442\u0440\u0430\u043D\u044F\u0435\u0442 \u043D\u0435\u0440\u043E\u0432\u043D\u043E\u0441\u0442\u0438 \u0438 \u043B\u0435\u0441\u0435\u043D\u043A\u0438 \u043D\u0430 \u043A\u0440\u0430\u044F\u0445." ) );
                ImGui::PopStyleVar();
                ImGui::SameLine();
                ImGui::SetNextItemWidth( standardComboWidth );
                if ( settings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3 ) {
                    settings.ResolutionScalePercent = std::clamp( settings.ResolutionScalePercent, 33, 100 );
                    const std::array<std::pair<const char*, int>, 6> fsrLevels = {{
                        { Tr( "Native with AA", u8"Nativ mit AA", u8"Natywna z AA", u8"\u041D\u0430\u0442\u0438\u0432 \u0441 AA" ), 100 },
                        { Tr( "High quality", u8"Hohe Qualit\u00E4t", u8"Wysoka jako\u015B\u0107", u8"\u0412\u044B\u0441\u043E\u043A\u043E\u0435 \u043A\u0430\u0447\u0435\u0441\u0442\u0432\u043E" ), 83 },
                        { Tr( "Quality", u8"Qualit\u00E4t", u8"Jako\u015B\u0107", u8"\u041A\u0430\u0447\u0435\u0441\u0442\u0432\u043E" ), 75 },
                        { Tr( "Balanced", u8"Ausgeglichen", u8"Zbalansowane", u8"\u0411\u0430\u043B\u0430\u043D\u0441" ), 66 },
                        { Tr( "Performance", u8"Leistung", u8"Wydajno\u015B\u0107", u8"\u041F\u0440\u043E\u0438\u0437\u0432\u043E\u0434\u0438\u0442." ), 50 },
                        { Tr( "Ultra Performance", u8"Max. Leistung", u8"Maks. wydajno\u015B\u0107", u8"\u041C\u0430\u043A\u0441. \u0441\u043A\u043E\u0440\u043E\u0441\u0442\u044C" ), 33 },
                    }};
                    if ( ImComboBox( "##ResolutionScalePercent", fsrLevels, &settings.ResolutionScalePercent ) ) {
                        ImGui::EndCombo();
                    }
                    SetWrappedItemTooltip( Tr(
                        "Balances FSR 3 image quality and performance.",
                        u8"Stellt das Verh\u00E4ltnis von FSR-3-Bildqualit\u00E4t und Leistung ein.",
                        u8"Reguluje balans jako\u015Bci obrazu FSR 3 i wydajno\u015Bci.",
                        u8"\u0411\u0430\u043B\u0430\u043D\u0441 \u043C\u0435\u0436\u0434\u0443 \u043A\u0430\u0447\u0435\u0441\u0442\u0432\u043E\u043C FSR 3 \u0438 \u0441\u043A\u043E\u0440\u043E\u0441\u0442\u044C\u044E." ) );
                } else {
                    int resolutionScale = SnapRenderScalePercentNonFSR( settings.ResolutionScalePercent );
                    if ( resolutionScale != settings.ResolutionScalePercent ) {
                        settings.ResolutionScalePercent = resolutionScale;
                        FixupSettings( settings );
                    }
                    if ( SliderRenderScalePercentNonFSR( "##ResolutionScalePercent", &resolutionScale ) ) {
                        settings.ResolutionScalePercent = resolutionScale;
                        FixupSettings( settings );
                    }
                    SetWrappedItemTooltip( Tr(
                        "Changes internal resolution; higher values show more detail but cost performance.",
                        u8"\u00C4ndert die interne Aufl\u00F6sung; h\u00F6here Werte zeigen mehr Details, kosten aber Leistung.",
                        u8"Zmienia wewn\u0119trzn\u0105 rozdzielczo\u015B\u0107; wy\u017Csze warto\u015Bci zwi\u0119kszaj\u0105 ostro\u015B\u0107 kosztem FPS.",
                        u8"\u0418\u0437\u043C\u0435\u043D\u044F\u0435\u0442 \u0432\u043D\u0443\u0442\u0440\u0435\u043D\u043D\u0435\u0435 \u0440\u0430\u0437\u0440\u0435\u0448\u0435\u043D\u0438\u0435; \u0432\u044B\u0448\u0435 \u0447\u0451\u0442\u043A\u043E\u0441\u0442\u044C, \u043D\u043E \u043D\u0438\u0436\u0435 FPS." ) );
                }
                ImGui::PopID();
            }

            ImText( vsyncLabelText, { vsyncLabelWidth, buttonWidth.y } ); ImGui::SameLine( 0.0f, 4.0f );
            MenuCheckbox( "##Enable VSync", &settings.EnableVSync );
            SetWrappedItemTooltip( Tr(
                "Matches frame presentation to the monitor refresh rate to prevent tearing.",
                u8"Passt die Bildausgabe an die Monitorfrequenz an und verhindert Bildrisse.",
                u8"Synchronizuje klatki z od\u015Bwie\u017Caniem monitora, eliminuj\u0105c rozrywanie obrazu.",
                u8"\u0421\u0438\u043D\u0445\u0440\u043E\u043D\u0438\u0437\u0438\u0440\u0443\u0435\u0442 \u043A\u0430\u0434\u0440\u044B \u0441 \u0447\u0430\u0441\u0442\u043E\u0442\u043E\u0439 \u043C\u043E\u043D\u0438\u0442\u043E\u0440\u0430." ) );
            ImGui::SameLine( 0.0f, 6.0f );

            if ( settings.FpsLimit > 0 ) {
                settings.FpsLimitLastEnabled = std::clamp( settings.FpsLimit, 10, 300 );
            }
            bool fpsLimitEnabled = settings.FpsLimit > 0;
            ImGui::BeginDisabled( settings.EnableVSync );
            ImText( Tr( "FPS Limit", u8"FPS-Limit", u8"Limit FPS", u8"\u041E\u0433\u0440. FPS" ), { fpsLimitLabelWidth, buttonWidth.y } ); ImGui::SameLine( 0.0f, 4.0f );
            if ( MenuCheckbox( "##Enable FPS Limit", &fpsLimitEnabled ) ) {
                settings.FpsLimit = fpsLimitEnabled ? settings.FpsLimitLastEnabled : 0;
            }
            SetWrappedItemTooltip( settings.EnableVSync
                ? Tr( "VSync controls the frame rate while enabled.", u8"Bei aktivem VSync bestimmt VSync die Bildrate.", u8"Gdy VSync jest w\u0142\u0105czony, to on kontroluje p\u0142ynno\u015B\u0107.", u8"\u041F\u0440\u0438 \u0432\u043A\u043B\u044E\u0447\u0435\u043D\u043D\u043E\u043C VSync \u0447\u0430\u0441\u0442\u043E\u0442\u0443 \u043A\u0430\u0434\u0440\u043E\u0432 \u0437\u0430\u0434\u0430\u0451\u0442 \u043C\u043E\u043D\u0438\u0442\u043E\u0440." )
                : Tr( "Turns the FPS limit on or off.", u8"Schaltet das FPS-Limit ein oder aus.", u8"W\u0142\u0105cza lub wy\u0142\u0105cza limit FPS.", u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0438\u043B\u0438 \u043E\u0442\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u043B\u0438\u043C\u0438\u0442 FPS." ) );
            ImGui::SameLine();

            int inactiveFpsLimit = settings.FpsLimitLastEnabled;
            int* displayedFpsLimit = fpsLimitEnabled ? &settings.FpsLimit : &inactiveFpsLimit;
            ImGui::BeginDisabled( !fpsLimitEnabled );
            ImGui::SetNextItemWidth( standardComboWidth );
            ModernSliderInt( "##FPSLimit", displayedFpsLimit, 10, 300, "%d",
                ImGuiSliderFlags_AlwaysClamp,
                !fpsLimitEnabled || settings.EnableVSync,
                fpsLimitEnabled ? nullptr : Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ) );
            ImGui::EndDisabled();
            if ( fpsLimitEnabled ) {
                settings.FpsLimitLastEnabled = settings.FpsLimit;
            }
            ImGui::EndDisabled();
            SetWrappedItemTooltip( settings.EnableVSync
                ? Tr( "VSync controls the frame rate.", u8"Bei aktivem VSync bestimmt VSync die Bildrate.", u8"VSync kontroluje cz\u0119stotliwo\u015B\u0107 od\u015Bwie\u017Cania klatek.", u8"\u0427\u0430\u0441\u0442\u043E\u0442\u0443 \u043A\u0430\u0434\u0440\u043E\u0432 \u043A\u043E\u043D\u0442\u0440\u043E\u043B\u0438\u0440\u0443\u0435\u0442 VSync." )
                : (fpsLimitEnabled
                    ? Tr( "Sets the maximum frame rate.", u8"Legt die maximale Bildrate fest.", u8"Okre\u015Bla maksymaln\u0105 liczb\u0119 klatek na sekund\u0119.", u8"\u0417\u0430\u0434\u0430\u0451\u0442 \u043C\u0430\u043A\u0441\u0438\u043C\u0443\u043C FPS." )
                    : Tr( "Enable the limit to choose a maximum frame rate.", u8"Aktiviere das Limit, um eine maximale Bildrate festzulegen.", u8"W\u0142\u0105cz limit, aby wybra\u0107 maksymaln\u0105 liczb\u0119 klatek.", u8"\u0412\u043A\u043B\u044E\u0447\u0438\u0442\u0435 \u043B\u0438\u043C\u0438\u0442, \u0447\u0442\u043E\u0431\u044B \u0437\u0430\u0434\u0430\u0442\u044C \u043C\u0430\u043A\u0441\u0438\u043C\u0443\u043C FPS." )) );
            ImGui::PopItemWidth();
            ImGui::PushItemWidth( standardComboWidth );
            ImText( Tr( "HDR & Bloom", u8"HDR & Bloom", u8"HDR i Bloom", u8"HDR \u0438 Bloom" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            MenuCheckbox( "##Enable HDR Tone Mapping", &settings.EnableHDR );
            SetWrappedItemTooltip( Tr(
                "Toggles HDR tone mapping and bloom.",
                u8"Schaltet HDR-Tonemapping und Bloom ein oder aus.",
                u8"W\u0142\u0105cza lub wy\u0142\u0105cza HDR oraz efekt Bloom.",
                u8"\u0412\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0438\u043B\u0438 \u043E\u0442\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u0442\u043E\u043D\u043E\u043C\u0435\u043F\u043F\u0438\u043D\u0433 HDR \u0438 Bloom." ) );
            ImGui::SameLine();
            ImGui::BeginDisabled( !settings.EnableHDR );
            ImGui::SetNextItemWidth( standardComboWidth );
            char bloomText[16] = {};
            if ( settings.EnableHDR ) {
                std::snprintf( bloomText, sizeof(bloomText), "%.2f", settings.BloomStrength );
            } else {
                std::snprintf( bloomText, sizeof(bloomText), "%s", GetLocalizedOffText() );
            }
            SliderNormalizedUiStrength( "##HDRBloomStrength", &settings.BloomStrength,
                !settings.EnableHDR, bloomText );
            ImGui::EndDisabled();
            SetWrappedItemTooltip( Tr(
                "Adjusts HDR bloom strength (0.00 = tone mapping without bloom).",
                u8"Passt die Bloom-St\u00E4rke an (0.00 = reines Tonemapping ohne Bloom).",
                u8"Reguluje si\u0142\u0119 po\u015Bwiaty Bloom (0.00 = samo tonowanie bez Bloom).",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 Bloom (0.00 = \u0442\u043E\u043B\u044C\u043A\u043E \u0442\u043E\u043D\u043E\u043C\u0435\u043F\u043F\u0438\u043D\u0433 \u0431\u0435\u0437 Bloom)." ) );
            ImGui::PopItemWidth();
            ImGui::EndGroup();
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 0 );
            DrawSectionCard( ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
            ImGui::GetWindowDrawList()->ChannelsMerge();
        }

        ImGui::SameLine( 0.0f, style.ItemSpacing.x + 10.0f );

        {
            ImGui::GetWindowDrawList()->ChannelsSplit( 2 );
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 1 );
            ImGui::BeginGroup();

            ImText( Tr( "Gamma", u8"Gamma", u8"Gamma", u8"\u0413\u0430\u043C\u043C\u0430" ), buttonWidth ); ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            SliderDisplayTuningStrength( "##Contrast", &settings.GammaValue );
            SetWrappedItemTooltip( Tr(
                "Adjusts midtone brightness (gamma).",
                u8"Passt die Helligkeit der Mittelt\u00F6ne (Gamma) an.",
                u8"Reguluje jasno\u015B\u0107 p\u00F3\u0142ton\u00F3w (gamma).",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0433\u0430\u043C\u043C\u0443 (\u044F\u0440\u043A\u043E\u0441\u0442\u044C \u0441\u0440\u0435\u0434\u043D\u0438\u0445 \u0442\u043E\u043D\u043E\u0432)." ) );

            ImText( Tr( "Brightness", u8"Helligkeit", u8"Jasno\u015B\u0107", u8"\u042F\u0440\u043A\u043E\u0441\u0442\u044C" ), buttonWidth ); ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            SliderDisplayTuningStrength( "##Brightness", &settings.BrightnessValue );
            SetWrappedItemTooltip( Tr(
                "Adjusts image brightness.",
                u8"Passt die Bildhelligkeit an.",
                u8"Reguluje jasno\u015B\u0107 obrazu.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u044F\u0440\u043A\u043E\u0441\u0442\u044C." ) );

            ImText( Tr( "Saturation", u8"Farbs\u00E4ttigung", u8"Nasycenie", u8"\u041D\u0430\u0441\u044B\u0449\u0435\u043D\u043D\u043E\u0441\u0442\u044C" ), buttonWidth ); ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            SliderDisplayTuningStrength( "##Saturation", &settings.SaturationValue );
            SetWrappedItemTooltip( Tr(
                "Adjusts overall color saturation.",
                u8"Passt die allgemeine Farbs\u00E4ttigung an.",
                u8"Reguluje og\u00F3lne nasycenie kolor\u00F3w.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u043E\u0431\u0449\u0443\u044E \u043D\u0430\u0441\u044B\u0449\u0435\u043D\u043D\u043E\u0441\u0442\u044C \u0446\u0432\u0435\u0442\u043E\u0432." ) );

            const std::array<std::tuple<const char*, GothicRendererSettings::E_WeatherSystem, const char*>, 4> weatherSystems = {{
                {
                    Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ),
                    GothicRendererSettings::WEATHER_OFF,
                    Tr(
                        "Disables precipitation, weather overcast, puddles, dynamic clouds, and dynamic snow.",
                        u8"Deaktiviert Niederschlag, Wetterbew\u00F6lkung, Pf\u00FCtzen, dynamische Wolken und Schneedecke.",
                        u8"Wy\u0142\u0105cza opady, zachmurzenie, ka\u0142u\u017Ce, dynamiczne chmury i dynamiczny \u015Bnieg.",
                        u8"\u041E\u0442\u043A\u043B\u044E\u0447\u0430\u0435\u0442 \u043E\u0441\u0430\u0434\u043A\u0438, \u043E\u0431\u043B\u0430\u0447\u043D\u043E\u0441\u0442\u044C, \u043B\u0443\u0436\u0438, \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0435 \u043E\u0431\u043B\u0430\u043A\u0430 \u0438 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0439 \u0441\u043D\u0435\u0433." )
                },
                {
                    Tr( "Simple", u8"Einfach", u8"Prosty", u8"\u041F\u0440\u043E\u0441\u0442\u043E\u0439" ),
                    GothicRendererSettings::WEATHER_SIMPLE,
                    Tr(
                        "Renders precipitation, cloud deck, and normal rain sheen without puddles, dynamic clouds, or snow cover.",
                        u8"Zeigt Niederschlag, Wolkenschicht und normalen Regenglanz ohne Pf\u00FCtzen, dynamische Wolken oder Schneedecke.",
                        u8"Renderuje opady, warstw\u0119 chmur i zwyk\u0142y po\u0142ysk deszczu bez ka\u0142u\u017C, dynamicznych chmur i pokrywy \u015Bnie\u017Cnej.",
                        u8"\u041E\u0442\u043E\u0431\u0440\u0430\u0436\u0430\u0435\u0442 \u043E\u0441\u0430\u0434\u043A\u0438, \u043E\u0431\u043B\u0430\u0447\u043D\u044B\u0439 \u0441\u043B\u043E\u0439 \u0438 \u043E\u0431\u044B\u0447\u043D\u044B\u0439 \u0431\u043B\u0435\u0441\u043A \u0434\u043E\u0436\u0434\u044F \u0431\u0435\u0437 \u043B\u0443\u0436, \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u0445 \u043E\u0431\u043B\u0430\u043A\u043E\u0432 \u0438 \u0441\u043D\u0435\u0436\u043D\u043E\u0433\u043E \u043F\u043E\u043A\u0440\u043E\u0432\u0430." )
                },
                {
                    Tr( "Standard", u8"Standard", u8"Standardowy", u8"\u0421\u0442\u0430\u043D\u0434\u0430\u0440\u0442" ),
                    GothicRendererSettings::WEATHER_STANDARD,
                    Tr(
                        "Full weather with dynamic clouds, rain puddles, and snow cover during in-game snowfall.",
                        u8"Volles Wettersystem mit dynamischen Wolken, Regenpf\u00FCtzen und Schneedecke bei Schneefall im Spiel.",
                        u8"Pe\u0142ny system pogody z dynamicznymi chmurami, ka\u0142u\u017Cami oraz pokryw\u0105 \u015Bnie\u017Cn\u0105 podczas opad\u00F3w \u015Bniegu w grze.",
                        u8"\u041F\u043E\u043B\u043D\u0430\u044F \u0441\u0438\u0441\u0442\u0435\u043C\u0430 \u043F\u043E\u0433\u043E\u0434\u044B \u0441 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u043C\u0438 \u043E\u0431\u043B\u0430\u043A\u0430\u043C\u0438, \u043B\u0443\u0436\u0430\u043C\u0438 \u0438 \u0441\u043D\u0435\u0436\u043D\u044B\u043C \u043F\u043E\u043A\u0440\u043E\u0432\u043E\u043C \u043F\u0440\u0438 \u0441\u043D\u0435\u0433\u043E\u043F\u0430\u0434\u0435 \u0432 \u0438\u0433\u0440\u0435." )
                },
                {
                    Tr( "Winter", u8"Winter", u8"Zima", u8"\u0417\u0438\u043C\u0430" ),
                    GothicRendererSettings::WEATHER_WINTER,
                    Tr(
                        "Replaces in-game rain with snowfall, dynamic clouds, and permanent snow cover.",
                        u8"Ersetzt Regen im Spiel durch Schneefall mit dynamischen Wolken und dauerhafter Schneedecke.",
                        u8"Zast\u0119puje deszcz w grze opadami \u015Bniegu z dynamicznymi chmurami i sta\u0142\u0105 pokryw\u0105 \u015Bnie\u017Cn\u0105.",
                        u8"\u0417\u0430\u043C\u0435\u043D\u044F\u0435\u0442 \u0434\u043E\u0436\u0434\u044C \u0432 \u0438\u0433\u0440\u0435 \u0441\u043D\u0435\u0433\u043E\u043F\u0430\u0434\u043E\u043C \u0441 \u0434\u0438\u043D\u0430\u043C\u0438\u0447\u0435\u0441\u043A\u0438\u043C\u0438 \u043E\u0431\u043B\u0430\u043A\u0430\u043C\u0438 \u0438 \u043F\u043E\u0441\u0442\u043E\u044F\u043D\u043D\u044B\u043C \u0441\u043D\u0435\u0436\u043D\u044B\u043C \u043F\u043E\u043A\u0440\u043E\u0432\u043E\u043C." )
                },
            }};
            ImText( Tr( "Weather System", u8"Wettersystem", u8"System pogody", u8"\u0421\u0438\u0441\u0442\u0435\u043C\u0430 \u043F\u043E\u0433\u043E\u0434\u044B" ), buttonWidth ); ImGui::SameLine();
            settings.WeatherSystem = GothicRendererSettings::WeatherSystemOrDefault(
                static_cast<int>(settings.WeatherSystem) );
            GothicRendererSettings::E_WeatherSystem matchedWeatherPreset = settings.WeatherSystem;
            const bool weatherSystemCustom = settings.AdvancedPerformanceOptions
                && !settings.DetectMatchingWeatherSystemPreset( matchedWeatherPreset );
            if ( !weatherSystemCustom ) {
                settings.WeatherSystem = matchedWeatherPreset;
            }
            const auto weatherSystemIt = std::find_if(
                weatherSystems.begin(), weatherSystems.end(),
                [matchedWeatherPreset]( const auto& item ) {
                    return std::get<1>( item ) == matchedWeatherPreset;
                } );
            const char* weatherSystemPreview = weatherSystemCustom
                ? Tr( "Custom", u8"Individuell", u8"W\u0142asny", u8"\u0421\u0432\u043E\u0439" )
                : ( weatherSystemIt != weatherSystems.end()
                    ? std::get<0>( *weatherSystemIt )
                    : Tr( "Custom", u8"Individuell", u8"W\u0142asny", u8"\u0421\u0432\u043E\u0439" ) );
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( ImGui::BeginCombo( "##WeatherSystem", weatherSystemPreview ) ) {
                for ( const auto& item : weatherSystems ) {
                    const bool isSelected = !weatherSystemCustom && matchedWeatherPreset == std::get<1>( item );
                    if ( ImGui::Selectable( std::get<0>( item ), isSelected ) ) {
                        settings.WeatherSystem = std::get<1>( item );
                        settings.ApplyWeatherSystemSettings();
                    }
                    if ( isSelected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                    if ( std::get<2>( item ) ) {
                        SetWrappedItemTooltip( std::get<2>( item ) );
                    }
                }
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Selects weather complexity and mode (Off, Simple, Standard, or Winter).",
                u8"W\u00E4hlt Detailgrad und Modus des Wettersystems (Aus, Einfach, Standard oder Winter).",
                u8"Wybiera tryb i szczeg\u00F3\u0142owo\u015B\u0107 pogody (Wy\u0142., Prosty, Standardowy lub Zima).",
                u8"\u0412\u044B\u0431\u0438\u0440\u0430\u0435\u0442 \u0440\u0435\u0436\u0438\u043C \u0438 \u0434\u0435\u0442\u0430\u043B\u0438\u0437\u0430\u0446\u0438\u044E \u043F\u043E\u0433\u043E\u0434\u044B (\u0412\u044B\u043A\u043B., \u041F\u0440\u043E\u0441\u0442\u043E\u0439, \u0421\u0442\u0430\u043D\u0434\u0430\u0440\u0442, \u0417\u0438\u043C\u0430)." ) );

            ImText( Tr( "Motion Blur", u8"Bewegungsunsch\u00E4rfe", u8"Rozmycie w ruchu", u8"\u0420\u0430\u0437\u043C\u044B\u0442\u0438\u0435 \u0434\u0432\u0438\u0436\u0435\u043D\u0438\u044F" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            CoupledStrengthCheckbox( "##Enable Motion Blur", "MotionBlurStrength",
                &settings.EnableMotionBlur, &settings.MotionBlurStrength, 1.0f );
            SetWrappedItemTooltip( Tr(
                "Adds motion blur during movement and camera rotation.",
                u8"Erzeugt Bewegungsunsch\u00E4rfe bei Bewegung und Kameradrehung.",
                u8"Dodaje rozmycie w ruchu podczas poruszania si\u0119 i obrotu kamery.",
                u8"\u0414\u043E\u0431\u0430\u0432\u043B\u044F\u0435\u0442 \u0440\u0430\u0437\u043C\u044B\u0442\u0438\u0435 \u043F\u0440\u0438 \u0434\u0432\u0438\u0436\u0435\u043D\u0438\u0438 \u0438 \u043F\u043E\u0432\u043E\u0440\u043E\u0442\u0435 \u043A\u0430\u043C\u0435\u0440\u044B." ) );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            CoupledStrengthSlider( "##MotionBlurStrength", "MotionBlurStrength",
                &settings.EnableMotionBlur, &settings.MotionBlurStrength );
            SetWrappedItemTooltip( Tr(
                "Adjusts motion blur intensity.",
                u8"Passt die St\u00E4rke der Bewegungsunsch\u00E4rfe an.",
                u8"Reguluje si\u0142\u0119 rozmycia w ruchu.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u0440\u0430\u0437\u043C\u044B\u0442\u0438\u044F \u0434\u0432\u0438\u0436\u0435\u043D\u0438\u044F." ) );
            ImGui::EndGroup();
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 0 );
            DrawSectionCard( ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
            ImGui::GetWindowDrawList()->ChannelsMerge();
        }

        ImGui::Dummy( ImVec2( 0.0f, 6.0f ) );

        {
            ImGui::GetWindowDrawList()->ChannelsSplit( 2 );
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 1 );
            ImGui::BeginGroup();
            ImGui::PushItemWidth( controlWidth );

            ImText( Tr( "Texture Quality", u8"Texturqualit\u00E4t", u8"Jako\u015B\u0107 tekstur", u8"\u041A\u0430\u0447\u0435\u0441\u0442\u0432\u043E \u0442\u0435\u043A\u0441\u0442\u0443\u0440" ), buttonWidth ); ImGui::SameLine();
            const std::array<std::pair<const char*, int>, 6> QualityOptions = {{
                { Tr( "Very Low", u8"Sehr niedrig", u8"B. niska", u8"\u041E\u0447\u0435\u043D\u044C \u043D\u0438\u0437\u043A\u043E\u0435" ), static_cast<int>(TX_QUALITY::VeryLow) },
                { Tr( "Low", u8"Niedrig", u8"Niska", u8"\u041D\u0438\u0437\u043A\u043E\u0435" ), static_cast<int>(TX_QUALITY::Low) },
                { Tr( "Medium", u8"Mittel", u8"\u015Arednia", u8"\u0421\u0440\u0435\u0434\u043D\u0435\u0435" ), static_cast<int>(TX_QUALITY::Medium) },
                { Tr( "High", u8"Hoch", u8"Wysoka", u8"\u0412\u044B\u0441\u043E\u043A\u043E\u0435" ), static_cast<int>(TX_QUALITY::High) },
                { Tr( "Very High", u8"Sehr hoch", u8"B. wysoka", u8"\u041E\u0447\u0435\u043D\u044C \u0432\u044B\u0441\u043E\u043A\u043E\u0435" ), static_cast<int>(TX_QUALITY::VeryHigh) },
                { Tr( "Extreme", u8"Extrem", u8"Ekstremalna", u8"\u041C\u0430\u043A\u0441\u0438\u043C\u0443\u043C" ), static_cast<int>(TX_QUALITY::MAX) }, // TODO: this should depend on the GPU capabilities like in the original game
            }};

            if (settings.textureMaxSize > QualityOptions.back().second) {
                settings.textureMaxSize = QualityOptions.back().second;
                Engine::GAPI->UpdateTextureMaxSize();
            }
            if (settings.textureMaxSize < QualityOptions.front().second) {
                settings.textureMaxSize = QualityOptions.front().second;
                Engine::GAPI->UpdateTextureMaxSize();
            }

            if (ImComboBoxC("##TextureQuality", QualityOptions, &settings.textureMaxSize, []{
                Engine::GAPI->UpdateTextureMaxSize();
            } ))
            {
                ImGui::EndCombo();
            }
            SetWrappedItemTooltip( Tr(
                "Higher texture quality shows finer detail but uses more video memory.",
                u8"H\u00F6here Texturqualit\u00E4t zeigt feinere Details, ben\u00F6tigt aber mehr Videospeicher.",
                u8"Wy\u017Csza jako\u015B\u0107 tekstur zwi\u0119ksza szczeg\u00F3\u0142y, lecz zu\u017Cywa wi\u0119cej VRAM.",
                u8"\u0411\u043E\u043B\u044C\u0448\u0435\u0435 \u043A\u0430\u0447\u0435\u0441\u0442\u0432\u043E \u0442\u0435\u043A\u0441\u0442\u0443\u0440 \u0447\u0451\u0442\u0447\u0435, \u043D\u043E \u0442\u0440\u0435\u0431\u0443\u0435\u0442 \u0431\u043E\u043B\u044C\u0448\u0435 \u0432\u0438\u0434\u0435\u043E\u043F\u0430\u043C\u044F\u0442\u0438." ) );

            const std::array<std::pair<const char*, GothicRendererSettings::E_ShadowQuality>, 6> shadowQualities = {{
                {Tr( "Off", u8"Aus", u8"Wy\u0142.", u8"\u0412\u044B\u043A\u043B." ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_OFF},
                {Tr( "Low", u8"Niedrig", u8"Niska", u8"\u041D\u0438\u0437\u043A\u043E\u0435" ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_LOW},
                {Tr( "Medium", u8"Mittel", u8"\u015Arednia", u8"\u0421\u0440\u0435\u0434\u043D\u0435\u0435" ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_MEDIUM},
                {Tr( "High", u8"Hoch", u8"Wysoka", u8"\u0412\u044B\u0441\u043E\u043A\u043E\u0435" ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_HIGH},
                {Tr( "Very High", u8"Sehr hoch", u8"B. wysoka", u8"\u041E\u0447\u0435\u043D\u044C \u0432\u044B\u0441\u043E\u043A\u043E\u0435" ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH},
                {Tr( "Extreme", u8"Extrem", u8"Ekstremalna", u8"\u041C\u0430\u043A\u0441\u0438\u043C\u0443\u043C" ), GothicRendererSettings::E_ShadowQuality::SHADOW_QUALITY_EXTREME},
            }};

            ImText( Tr( "Shadow Quality", u8"Schattenqualit\u00E4t", u8"Jako\u015B\u0107 cieni", u8"\u041A\u0430\u0447\u0435\u0441\u0442\u0432\u043E \u0442\u0435\u043D\u0435\u0439" ), buttonWidth ); ImGui::SameLine();
            auto matchedShadowQuality = GothicRendererSettings::ShadowQualityOrDefault(
                static_cast<int>(settings.ShadowQuality) );
            const bool shadowQualityCustom = settings.AdvancedPerformanceOptions
                && !DetectMatchingShadowQualityPreset( settings, matchedShadowQuality );
            if ( !shadowQualityCustom && settings.AdvancedPerformanceOptions ) {
                settings.ShadowQuality = matchedShadowQuality;
            }
            const auto shadowQualityOrDefault = matchedShadowQuality;
            const auto shadowQualityIt = std::find_if(
                shadowQualities.begin(), shadowQualities.end(),
                [shadowQualityOrDefault]( const auto& quality ) {
                    return quality.second == shadowQualityOrDefault;
                } );
            const char* shadowQualityPreview = shadowQualityCustom
                ? Tr( "Custom", u8"Individuell", u8"W\u0142asna", u8"\u0421\u0432\u043E\u0451" )
                : ( shadowQualityIt != shadowQualities.end()
                    ? shadowQualityIt->first
                    : Tr( "Custom", u8"Individuell", u8"W\u0142asna", u8"\u0421\u0432\u043E\u0451" ) );
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( ImGui::BeginCombo( "##ShadowQuality", shadowQualityPreview ) ) {
                for ( const auto& quality : shadowQualities ) {
                    const bool isSelected = !shadowQualityCustom && settings.ShadowQuality == quality.second;
                    if ( ImGui::Selectable( quality.first, isSelected ) ) {
                        settings.ShadowQuality = quality.second;
                        // A direct Shadow Quality change resets only the CSM
                        // and pointlight shadow values. Other Advanced options
                        // remain untouched, so this change cannot invalidate
                        // their shader permutations.
                        ResetShadowOverridesToCurrentQuality( settings );
                        // Shadow Quality is fully represented in the runtime
                        // shadow constant buffer; no shader reload is needed.
                        // Do not synchronously flush all renderer/worker
                        // queues when a profile disables pointlight shadows.
                        // The lighting and shadow passes already skip them
                        // from the next frame; the resources remain resident
                        // but unused and are released during normal
                        // world/device teardown or reallocated if needed.
                    }
                    if ( isSelected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if ( shadowQualityCustom ) {
                SetWrappedItemTooltip( Tr(
                    "Advanced shadow settings differ from standard profiles.",
                    u8"Die erweiterten Schatteneinstellungen weichen von den Profilen ab.",
                    u8"Zaawansowane ustawienia cieni r\u00F3\u017Cni\u0105 si\u0119 od profili.",
                    u8"\u0414\u043E\u043F. \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0438 \u0442\u0435\u043D\u0435\u0439 \u043E\u0442\u043B\u0438\u0447\u0430\u044E\u0442\u0441\u044F \u043E\u0442 \u043F\u0440\u043E\u0444\u0438\u043B\u0435\u0439." ) );
            } else {
                SetWrappedItemTooltip( Tr(
                    "Applies a profile for world and pointlight shadows.",
                    u8"Wendet ein Profil f\u00FCr Welt- und Punktlichtschatten an.",
                    u8"Stosuje profil dla cieni \u015Bwiata i \u015Bwiate\u0142 punktowych.",
                    u8"\u041F\u0440\u0438\u043C\u0435\u043D\u044F\u0435\u0442 \u043F\u0440\u043E\u0444\u0438\u043B\u044C \u0434\u043B\u044F \u0442\u0435\u043D\u0435\u0439 \u043C\u0438\u0440\u0430 \u0438 \u0442\u043E\u0447\u0435\u0447\u043D\u044B\u0445." ) );
            }

            ImText( Tr( "World Draw Distance", u8"Weltsichtweite", u8"Zasi\u0119g \u015Bwiata", u8"\u0414\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u043C\u0438\u0440\u0430" ), buttonWidth ); ImGui::SameLine();
            ModernSliderInt( "##SectionDrawRadius", &settings.SectionDrawRadius, 1, 10, "%d", ImGuiSliderFlags_::ImGuiSliderFlags_ClampOnInput );
            SetWrappedItemTooltip( Tr(
                "Sets how far terrain and buildings remain visible.",
                u8"Legt fest, wie weit Gel\u00E4nde und Geb\u00E4ude sichtbar bleiben.",
                u8"Okre\u015Bla odleg\u0142o\u015B\u0107 widzenia terenu i budynk\u00F3w.",
                u8"\u0417\u0430\u0434\u0430\u0451\u0442 \u0434\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u0432\u0438\u0434\u0438\u043C\u043E\u0441\u0442\u0438 \u043B\u0430\u043D\u0434\u0448\u0430\u0444\u0442\u0430 \u0438 \u0437\u0434\u0430\u043D\u0438\u0439." ) );

            int objectDrawDistance = ObjectDrawDistanceMetersToUi( settings.OutdoorSmallVobDrawRadius );
            ImText( Tr( "Object Draw Distance", u8"Objektsichtweite", u8"Zasi\u0119g obiekt\u00F3w", u8"\u0414\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u043E\u0431\u044A\u0435\u043A\u0442\u043E\u0432" ), buttonWidth ); ImGui::SameLine();
            if ( ModernSliderInt( "##OutdoorSmallVobDrawRadius", &objectDrawDistance, OBJECT_DRAW_DISTANCE_UI_MIN, OBJECT_DRAW_DISTANCE_UI_MAX, "%d", ImGuiSliderFlags_::ImGuiSliderFlags_ClampOnInput ) ) {
                settings.OutdoorSmallVobDrawRadius = ObjectDrawDistanceUiToMeters( objectDrawDistance );
            }
            SetWrappedItemTooltip( Tr(
                "Sets how far objects and vegetation remain visible.",
                u8"Legt fest, wie weit Objekte und Vegetation sichtbar bleiben.",
                u8"Okre\u015Bla odleg\u0142o\u015B\u0107 widzenia obiekt\u00F3w i ro\u015Blin.",
                u8"\u0417\u0430\u0434\u0430\u0451\u0442 \u0434\u0430\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u0432\u0438\u0434\u0438\u043C\u043E\u0441\u0442\u0438 \u043E\u0431\u044A\u0435\u043A\u0442\u043E\u0432 \u0438 \u0440\u0430\u0441\u0442\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0441\u0442\u0438." ) );

            settings.GrassDetailsLevel = std::clamp( settings.GrassDetailsLevel, 0, 4 );
            ImText( Tr( "Grass Details", u8"Grasdetails", u8"Szczeg\u00F3\u0142y trawy", u8"\u0414\u0435\u0442\u0430\u043B\u0438 \u0442\u0440\u0430\u0432\u044B" ), buttonWidth ); ImGui::SameLine();
            ModernSliderInt( "##GrassDetailsLevel", &settings.GrassDetailsLevel,
                0, 4, "%d", ImGuiSliderFlags_::ImGuiSliderFlags_ClampOnInput );
            SetWrappedItemTooltip( Tr(
                "Controls grass density; higher values show more grass.",
                u8"Steuert die Grasdichte; h\u00F6here Werte zeigen mehr Gras.",
                u8"Reguluje g\u0119sto\u015B\u0107 trawy; wy\u017Csze warto\u015Bci to wi\u0119cej trawy.",
                u8"\u0413\u0443\u0441\u0442\u043E\u0442\u0430 \u0442\u0440\u0430\u0432\u044B; \u0432\u044B\u0448\u0435 \u2014 \u0431\u043E\u043B\u044C\u0448\u0435 \u0442\u0440\u0430\u0432\u044B." ) );

            const bool ambientOcclusionAvailable = !FeatureLevel10Compatibility;
            bool ambientOcclusionEnabled = ambientOcclusionAvailable && settings.AoMode == AOMode::AO_XEGTAO;
            ImText( Tr( "Ambient Occlusion", u8"Umgebungsverdeckung", u8"Okluzja otoczenia", u8"\u0417\u0430\u0442\u0435\u043D\u0435\u043D\u0438\u0435 (AO)" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            ImGui::BeginDisabled( !ambientOcclusionAvailable );
            if ( CoupledStrengthCheckbox( "##Enable Ambient Occlusion", "AOStrength",
                    &ambientOcclusionEnabled, &settings.AOStrength, 1.0f ) ) {
                settings.AoMode = ambientOcclusionEnabled ? AOMode::AO_XEGTAO : AOMode::AO_NONE;
            }
            ImGui::EndDisabled();
            const char* aoUnavailableTooltip = Tr(
                "Requires Direct3D 11 (Feature Level 11.0).",
                u8"Ben\u00F6tigt Direct3D 11 (Feature Level 11.0).",
                u8"Wymaga Direct3D 11 (Feature Level 11.0).",
                u8"\u0422\u0440\u0435\u0431\u0443\u0435\u0442\u0441\u044F Direct3D 11 (Feature Level 11.0)." );
            SetWrappedItemTooltip( ambientOcclusionAvailable
                ? Tr(
                    "Adds soft shading where objects and surfaces are close together.",
                    u8"Erzeugt weiche Abdunklungen an Kontaktstellen und zwischen nahen Objekten.",
                    u8"Dodaje mi\u0119kkie cienie w miejscach styku powierzchni.",
                    u8"\u0414\u043E\u0431\u0430\u0432\u043B\u044F\u0435\u0442 \u043C\u044F\u0433\u043A\u0438\u0435 \u0442\u0435\u043D\u0438 \u043D\u0430 \u0441\u0442\u044B\u043A\u0430\u0445 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0435\u0439." )
                : aoUnavailableTooltip );
            ImGui::SameLine();
            ImGui::BeginDisabled( !ambientOcclusionAvailable );
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( CoupledStrengthSlider( "##AOStrength", "AOStrength",
                    &ambientOcclusionEnabled, &settings.AOStrength ) ) {
                settings.AoMode = ambientOcclusionEnabled ? AOMode::AO_XEGTAO : AOMode::AO_NONE;
            }
            ImGui::EndDisabled();
            SetWrappedItemTooltip( ambientOcclusionAvailable
                ? Tr(
                    "Adjusts the intensity of the ambient shading.",
                    u8"Passt die St\u00E4rke der Umgebungsverdeckung an.",
                    u8"Reguluje intensywno\u015B\u0107 okluzji otoczenia.",
                    u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0438\u043D\u0442\u0435\u043D\u0441\u0438\u0432\u043D\u043E\u0441\u0442\u044C \u0437\u0430\u0442\u0435\u043D\u0435\u043D\u0438\u044F." )
                : aoUnavailableTooltip );

            ImGui::PopItemWidth();
            ImGui::EndGroup();
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 0 );
            DrawSectionCard( ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
            ImGui::GetWindowDrawList()->ChannelsMerge();
        }

        ImGui::SameLine( 0.0f, style.ItemSpacing.x + 10.0f );

        {
            ImGui::GetWindowDrawList()->ChannelsSplit( 2 );
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 1 );
            ImGui::BeginGroup();

            const bool hasNormalmaps = !Engine::GAPI || Engine::GAPI->HasAvailableNormalmaps();
            const char* surfaceToggleTooltip = Tr(
                "Adds fine surface relief and depth.",
                u8"F\u00FCgt feine Relief- und Tiefendetails auf Oberfl\u00E4chen hinzu.",
                u8"Dodaje wypuk\u0142o\u015B\u0107 i g\u0142\u0119bi\u0119 powierzchniom.",
                u8"\u0414\u043E\u0431\u0430\u0432\u043B\u044F\u0435\u0442 \u0440\u0435\u043B\u044C\u0435\u0444 \u0438 \u0433\u043B\u0443\u0431\u0438\u043D\u0443 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u044F\u043C." );
            const char* surfaceSliderTooltip = Tr(
                "Adjusts the intensity of normal and displacement maps.",
                u8"Passt die St\u00E4rke von Normalmaps und Displacementmaps an.",
                u8"Reguluje si\u0142\u0119 map normalnych i przemieszcze\u0144.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u043A\u0430\u0440\u0442 \u043D\u043E\u0440\u043C\u0430\u043B\u0435\u0439 \u0438 \u0441\u043C\u0435\u0449\u0435\u043D\u0438\u044F." );
            const char* noNormalmapsNote = Tr(
                "NOTE: No normalmaps found, so this feature cannot be enabled.",
                "HINWEIS: Keine Normalmaps gefunden, daher kann die Funktion nicht aktiviert werden.",
                u8"UWAGA: Nie znaleziono normalmap, dlatego nie mo\u017Cna w\u0142\u0105czy\u0107 tej funkcji.",
                u8"\u041F\u0420\u0418\u041C\u0415\u0427\u0410\u041D\u0418\u0415: \u041A\u0430\u0440\u0442\u044B \u043D\u043E\u0440\u043C\u0430\u043B\u0435\u0439 \u043D\u0435 \u043D\u0430\u0439\u0434\u0435\u043D\u044B, \u043F\u043E\u044D\u0442\u043E\u043C\u0443 \u044D\u0442\u0443 \u0444\u0443\u043D\u043A\u0446\u0438\u044E \u043D\u0435\u043B\u044C\u0437\u044F \u0432\u043A\u043B\u044E\u0447\u0438\u0442\u044C." );
            std::string surfaceToggleCombined;
            std::string surfaceSliderCombined;
            if ( !hasNormalmaps ) {
                surfaceToggleCombined = std::string( surfaceToggleTooltip ) + "\n\n" + noNormalmapsNote;
                surfaceSliderCombined = std::string( surfaceSliderTooltip ) + "\n\n" + noNormalmapsNote;
            }
            const char* effectiveToggleTooltip = hasNormalmaps ? surfaceToggleTooltip : surfaceToggleCombined.c_str();
            const char* effectiveSliderTooltip = hasNormalmaps ? surfaceSliderTooltip : surfaceSliderCombined.c_str();
            ImGui::BeginDisabled( !hasNormalmaps );

            const bool prevAllowNormalmaps = settings.AllowNormalmaps;
            bool uiSurfaceEnabled = false;
            float uiSurfaceStrength = 0.0f;
            ImText( Tr( "Surface Detail", u8"Oberfl\u00E4chendetail", u8"Detale powierzchni", u8"\u0420\u0435\u043B\u044C\u0435\u0444 \u043F\u043E\u0432\u0435\u0440\u0445\u043D\u043E\u0441\u0442\u0435\u0439" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } );
            if ( !hasNormalmaps ) {
                SetWrappedItemTooltip( effectiveToggleTooltip );
            }
            ImGui::SameLine();
            if ( CoupledStrengthCheckbox( "##Enable Surface Detail", "SurfaceDetailStrength",
                    hasNormalmaps ? &settings.AllowNormalmaps : &uiSurfaceEnabled,
                    hasNormalmaps ? &settings.SurfaceDetailStrength : &uiSurfaceStrength, 1.0f ) && hasNormalmaps ) {
                settings.EnableParallaxOcclusionMapping = settings.AllowNormalmaps;
                if ( !prevAllowNormalmaps && settings.AllowNormalmaps ) {
                    if ( settings.AdvancedNormalmapStrength <= 0.0f ) {
                        settings.AdvancedNormalmapStrength = 1.0f;
                    }
                    Engine::GAPI->ReloadSurfaceDetailMaps();
                }
            }
            SetWrappedItemTooltip( effectiveToggleTooltip );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( CoupledStrengthSlider( "##SurfaceDetailStrength", "SurfaceDetailStrength",
                    hasNormalmaps ? &settings.AllowNormalmaps : &uiSurfaceEnabled,
                    hasNormalmaps ? &settings.SurfaceDetailStrength : &uiSurfaceStrength ) && hasNormalmaps ) {
                settings.EnableParallaxOcclusionMapping = settings.AllowNormalmaps;
                if ( !prevAllowNormalmaps && settings.AllowNormalmaps ) {
                    if ( settings.AdvancedNormalmapStrength <= 0.0f ) {
                        settings.AdvancedNormalmapStrength = 1.0f;
                    }
                    Engine::GAPI->ReloadSurfaceDetailMaps();
                }
            }
            SetWrappedItemTooltip( effectiveSliderTooltip );

            ImGui::EndDisabled();

            bool godRaysEnabled = settings.EnableGodRays;
            ImText( Tr( "Light Shafts", u8"Lichtstrahlen", u8"Promienie \u015Bwiat\u0142a", u8"\u041B\u0443\u0447\u0438 \u0441\u0432\u0435\u0442\u0430" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            if ( CoupledStrengthCheckbox( "##Enable Godrays", "GodRayStrength",
                    &godRaysEnabled, &settings.GodRayStrength, 1.0f ) ) {
                settings.EnableGodRays = godRaysEnabled;
                settings.NormalizeGodRayMode( FeatureLevel10Compatibility );
            }
            SetWrappedItemTooltip( Tr(
                "Adds sunbeams and light scattering.",
                u8"F\u00FCgt Sonnenstrahlen und Lichtstreuung hinzu.",
                u8"Dodaje promienie s\u0142oneczne i rozproszenie \u015Bwiat\u0142a.",
                u8"\u0414\u043E\u0431\u0430\u0432\u043B\u044F\u0435\u0442 \u0441\u043E\u043B\u043D\u0435\u0447\u043D\u044B\u0435 \u043B\u0443\u0447\u0438 \u0438 \u0440\u0430\u0441\u0441\u0435\u044F\u043D\u0438\u0435 \u0441\u0432\u0435\u0442\u0430." ) );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( CoupledStrengthSlider( "##GodrayStrength", "GodRayStrength",
                    &godRaysEnabled, &settings.GodRayStrength ) ) {
                settings.EnableGodRays = godRaysEnabled;
                settings.NormalizeGodRayMode( FeatureLevel10Compatibility );
            }
            SetWrappedItemTooltip( Tr(
                "Adjusts the intensity of sunbeams and light scattering.",
                u8"Passt die St\u00E4rke von Sonnenstrahlen und Lichtstreuung an.",
                u8"Reguluje intensywno\u015B\u0107 promieni i rozproszenia.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u0441\u043E\u043B\u043D\u0435\u0447\u043D\u044B\u0445 \u043B\u0443\u0447\u0435\u0439 \u0438 \u0440\u0430\u0441\u0441\u0435\u044F\u043D\u0438\u044F \u0441\u0432\u0435\u0442\u0430." ) );

            float depthOfFieldStrength = settings.DoFBokehRadius / 3.5f;
            ImText( Tr( "Depth of Field", u8"Tiefensch\u00E4rfe", u8"G\u0142\u0119bia ostro\u015Bci", u8"\u0413\u043B\u0443\u0431\u0438\u043D\u0430 \u0440\u0435\u0437\u043A\u043E\u0441\u0442\u0438" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            CoupledStrengthCheckbox( "##Enable Depth of Field", "DepthOfFieldBlurStrength",
                &settings.EnableDoF, &depthOfFieldStrength, 1.0f );
            SetWrappedItemTooltip( Tr(
                "Makes areas outside the focus blurred.",
                u8"Macht Bereiche au\u00DFerhalb des Fokus unscharf.",
                u8"Rozmywa obszary poza punktem ostro\u015Bci.",
                u8"\u0420\u0430\u0437\u043C\u044B\u0432\u0430\u0435\u0442 \u043E\u0431\u043B\u0430\u0441\u0442\u0438 \u0432\u043D\u0435 \u0444\u043E\u043A\u0443\u0441\u0430." ) );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            CoupledStrengthSlider( "##DepthOfFieldBlurStrength", "DepthOfFieldBlurStrength",
                &settings.EnableDoF, &depthOfFieldStrength );
            settings.DoFBokehRadius = depthOfFieldStrength * 3.5f;
            SetWrappedItemTooltip( Tr(
                "Adjusts the strength of depth-of-field blur.",
                u8"Passt die St\u00E4rke der Tiefenunsch\u00E4rfe an.",
                u8"Reguluje si\u0142\u0119 rozmycia g\u0142\u0119bi ostro\u015Bci.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u0440\u0430\u0437\u043C\u044B\u0442\u0438\u044F \u0433\u043B\u0443\u0431\u0438\u043D\u044B \u0440\u0435\u0437\u043A\u043E\u0441\u0442\u0438." ) );

#if defined(BUILD_GOTHIC_2_6_fix) || (defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F))
#if defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
            if ( haveWindAnimations )
#endif
            {
                bool windEffects = settings.AreWindEffectsEnabled();
                ImText( Tr( "Wind Effects", u8"Windeffekte", u8"Efekty wiatru", u8"\u042D\u0444\u0444\u0435\u043A\u0442\u044B \u0432\u0435\u0442\u0440\u0430" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
                if ( CoupledStrengthCheckbox( "##Enable Wind Effects", "WindEffectsStrength",
                        &windEffects, &settings.WindEffectsStrength, 1.0f ) ) {
                    settings.WindEffectsEnabled = windEffects
                        ? GothicRendererSettings::EWindEffectsState::ENABLED
                        : GothicRendererSettings::EWindEffectsState::DISABLED;
                }
                SetWrappedItemTooltip( Tr(
                    "Moves vegetation in the wind.",
                    u8"Bewegt die Vegetation im Wind.",
                    u8"Powoduje ko\u0142ysanie ro\u015Blin na wietrze.",
                    u8"\u041F\u043E\u043A\u0430\u0447\u0438\u0432\u0430\u0435\u0442 \u0440\u0430\u0441\u0442\u0438\u0442\u0435\u043B\u044C\u043D\u043E\u0441\u0442\u044C \u043D\u0430 \u0432\u0435\u0442\u0440\u0443." ) );
                ImGui::SameLine();
                ImGui::SetNextItemWidth( standardComboWidth );
                if ( CoupledStrengthSlider( "##WindEffectsStrength", "WindEffectsStrength",
                        &windEffects, &settings.WindEffectsStrength ) ) {
                    settings.WindEffectsEnabled = windEffects
                        ? GothicRendererSettings::EWindEffectsState::ENABLED
                        : GothicRendererSettings::EWindEffectsState::DISABLED;
                }
                SetWrappedItemTooltip( Tr(
                    "Adjusts how strongly vegetation moves in the wind.",
                    u8"Passt an, wie stark sich Vegetation im Wind bewegt.",
                    u8"Reguluje si\u0142\u0119 ruchu ro\u015Blin na wietrze.",
                    u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u043A\u043E\u043B\u0435\u0431\u0430\u043D\u0438\u044F \u0440\u0430\u0441\u0442\u0435\u043D\u0438\u0439 \u043D\u0430 \u0432\u0435\u0442\u0440\u0443." ) );

            }
#endif //BUILD_GOTHIC_2_6_fix

            bool waterReflections = settings.EnableSSR;
            ImText( Tr( "Water Reflections", u8"Wasserreflexionen", u8"Odbicia w wodzie", u8"\u041E\u0442\u0440\u0430\u0436\u0435\u043D\u0438\u044F \u0432 \u0432\u043E\u0434\u0435" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            if ( CoupledStrengthCheckbox( "##Enable Water Reflections", "WaterReflectionsStrength",
                    &waterReflections, &settings.SSRStrength, 1.0f ) ) {
                settings.EnableSSR = waterReflections;
            }
            SetWrappedItemTooltip( Tr(
                "Reflects the world on water surfaces.",
                u8"Spiegelt die Umgebung auf Wasserfl\u00E4chen.",
                u8"Odbija otoczenie na powierzchni wody.",
                u8"\u041E\u0442\u0440\u0430\u0436\u0435\u043D\u0438\u0435 \u043C\u0438\u0440\u0430 \u043D\u0430 \u0432\u043E\u0434\u0435." ) );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( standardComboWidth );
            if ( CoupledStrengthSlider( "##WaterReflectionsStrength", "WaterReflectionsStrength",
                    &waterReflections, &settings.SSRStrength ) ) {
                settings.EnableSSR = waterReflections;
            }
            SetWrappedItemTooltip( Tr(
                "Adjusts the intensity of water reflections.",
                u8"Passt die St\u00E4rke der Wasserreflexionen an.",
                u8"Reguluje intensywno\u015B\u0107 odbi\u0107 w wodzie.",
                u8"\u041D\u0430\u0441\u0442\u0440\u0430\u0438\u0432\u0430\u0435\u0442 \u0441\u0438\u043B\u0443 \u043E\u0442\u0440\u0430\u0436\u0435\u043D\u0438\u0439 \u0432 \u0432\u043E\u0434\u0435." ) );

            ImText( Tr( "Water Waves", u8"Wasserwellen", u8"Fale wodne", u8"\u0412\u043E\u043B\u043D\u044B \u043D\u0430 \u0432\u043E\u0434\u0435" ), { buttonWidth.x - toggleWidth - style.ItemSpacing.x, buttonWidth.y } ); ImGui::SameLine();
            MenuCheckbox( "##Enable Water Waves", &settings.AdvancedWaterAnimation );
            SetWrappedItemTooltip( Tr(
                "Simulates 3D waves and coastal surf with foam.",
                u8"Simuliert 3D-Wellen und K\u00FCstenbrandung mit Schaum.",
                u8"Symuluje tr\u00F3jwymiarowe fale i przybrze\u017Cn\u0105 pian\u0119.",
                u8"\u0421\u0438\u043C\u0443\u043B\u0438\u0440\u0443\u0435\u0442 3D-\u0432\u043E\u043B\u043D\u044B \u0438 \u043F\u0440\u0438\u0431\u043E\u0439 \u0441 \u043F\u0435\u043D\u043E\u0439." ) );
            ImGui::SameLine();

            const float rightGroupWidth = controlWidth;
            ImGui::AlignTextToFramePadding();
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + std::max( 0.0f, rightGroupWidth - versionTextSize.x ) );
            ImGui::TextDisabled( "%s", versionText.c_str() );

            ImGui::EndGroup();
            ImGui::GetWindowDrawList()->ChannelsSetCurrent( 0 );
            DrawSectionCard( ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
            ImGui::GetWindowDrawList()->ChannelsMerge();
        }

    }
    ImGui::End();
    ImGui::PopStyleVar( 3 );
    if ( m_centerSettingsWindowFrames > 0 ) {
        --m_centerSettingsWindowFrames;
    }

}
