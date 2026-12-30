#pragma once

#include "menu/MenuPage.h"
#include "menu/pages/AppMenuLayout.h"
#include "menu/pages/MainPage.h"
#include "menu/pages/SettingsPage.h"
#include "menu/pages/RomSelectPage.h"
#include "menu/pages/EmulatorButtonMapPage.h"
#include "menu/pages/MoveScreenPage.h"
#include "gfx/UiRenderer.h"

#include <cstdint>

class Emulator;
struct AppSettings;
class Platform;

// Top-level menu system. Owns all menu pages and drives the slide transition
// between them. Renders the active page into an offscreen buffer each frame,
// then composites it onto the real target with rounded corners.
//
// Transition model (ported from FrontendGo's MenuGo):
//   StartTransition(target, dir)  ->  m_transitionState slides 1->0 over
//   kTransitionSpeed seconds using a sine-eased progress value.
//   dir: +1 = target slides in from right, -1 = from left.
class AppMenu
{
public:
    // Layout constants are in pages/AppMenuLayout.h (shared with page files).
    static constexpr float kPanelCornerRadiusPx = 8.0f;
    static constexpr float kTransitionSpeed = 0.15f;
    static constexpr float kOpenCloseSpeed = 0.15f;

    void Initialize(UiRenderer &ui, VkFormat targetFormat, Emulator &emulator, AppSettings &settings,
                    Platform &platform, ButtonMappingProfile mappingProfile = ButtonMappingProfile::Vr);
    void Update(uint32_t buttonStates[3], uint32_t lastButtonStates[3], float deltaSeconds);
    void SubmitRawMappingInput(const ButtonMapper::MappedButton &button);
    void RenderToBuffer(UiRenderer &ui);
    void Draw(UiRenderer &ui, float x, float y);

    XrColor4f GetBackgroundColor() const;

    // Changes the logical-to-physical scale (see AppMenuLayout.h's
    // kMenuScale doc comment) at runtime - e.g. a resizable window
    // recomputing the largest integer scale that still fits every frame.
    // No-op if scale already matches (cheap to call unconditionally every
    // frame); otherwise re-renders the offscreen texture and re-bakes fonts
    // at the new physical resolution so text stays crisp at any size.
    void SetMenuScale(UiRenderer &ui, float scale);
    float GetMenuScale() const { return m_menuScale; }

    // Battery indicator drawn top-right of the header, ported from
    // FrontendGo's MenuGo::DrawMenu (the coloured fill block + "N%" text).
    // percent: 0-100 shows it: any value outside that range (default -1)
    // hides it entirely, so callers opt in explicitly instead of the
    // indicator silently showing a stale/fake reading. OpenXrApp polls the
    // real device battery via Platform::GetBatteryPercent (see
    // OpenXrApp::UpdateBatteryPercent); it stays hidden on both desktop
    // builds, which have no battery worth reading - the header clock drops
    // into the freed lower row when it is.
    void SetBatteryPercent(int percent) { m_batteryPercent = percent; }

    // Menu open/closed - closing lets the emulator screen show unobstructed
    // instead of always sitting under the menu panel. "Resume" and picking a
    // ROM both close it; callers are responsible for wiring some way back
    // in (a controller button, a keyboard key - see OpenXrApp/pc2d Main.cpp)
    // since AppMenu itself only tracks the state, not any particular input.
    // IsOpen() flips immediately. The select/back press that closes the menu
    // is filtered from gameplay until release; other inputs pass immediately.
    // IsVisible() stays true until the fade-out animation finishes, so
    // callers doing the render-gating (RenderMenuLayer/pc2d's Main.cpp)
    // should check IsVisible(), not IsOpen(), or the close animation never
    // gets a frame to actually show.
    bool IsOpen() const { return m_open; }
    void ApplyGameplayInputSuppression(uint32_t buttonStates[3]) const;
    // For platforms that read raw keys instead of the bitmask (pc2d's
    // keyboard bindings), which ApplyGameplayInputSuppression can't reach.
    bool SuppressesDesktopKey(uint32_t emuButton) const
    {
        return (m_suppressedMenuButtons[ButtonMapper::DeviceRightTouch] & ButtonMapper::ButtonMapping[emuButton]) != 0;
    }
    bool IsVisible() const { return m_visibility > 0.0f; }
    void Show() { m_open = true; }
    void Hide() { m_open = false; }
    void ToggleOpen() { m_open = !m_open; }

    // Set by MainPage's Exit entry (see Platform::SupportsExit); the app's
    // main loop polls it and does the actual exiting.
    void RequestExit() { m_exitRequested = true; }
    bool IsExitRequested() const { return m_exitRequested; }

    // 0 (fully closed) .. 1 (fully open) - drives the panel's fade/scale.
    // Composite callers multiply this into the panel's draw alpha.
    float GetVisibility() const { return m_visibility; }

private:
    void InitPages(UiRenderer &ui);
    void StartTransition(MenuPage *target, int dir);
    void RenderContent(UiRenderer &ui);

    MainPage m_mainPage;
    SettingsPage m_settingsPage;
    RomSelectPage m_romSelectPage;
    EmulatorButtonMapPage m_emulatorButtonMapPage;
    MoveScreenPage m_moveScreenPage;

    MenuPage *m_currentPage = nullptr;
    MenuPage *m_nextPage = nullptr;
    float m_transitionState = 0.0f;
    int m_transitionDir = 1;
    // A page switch requested while closed, applied on reopen instead of
    // immediately - see StartTransition/Update.
    MenuPage *m_pendingPage = nullptr;

    UiFontHandle m_titleFont;
    UiIconSet m_icons;
    UiMenuResources m_resources; // menuFont/smallFont/&m_icons - see UiMenuResources.h
    UiImageHandle m_offscreenTexture;
    float m_menuScale = kMenuScale; // see SetMenuScale

    int m_batteryPercent = -1;
    bool m_open = true;
    bool m_exitRequested = false;
    uint32_t m_suppressedMenuButtons[3]{};
    float m_visibility = 1.0f; // see IsVisible/GetVisibility - starts matching m_open, no animation at boot
};
