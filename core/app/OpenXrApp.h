#pragma once

#include "emu/Emulator.h"
#include "io/Platform.h"
#include "io/Settings.h"
#include "gfx/VulkanRenderer.h"
#include "input/XrInput.h"
#include "menu/AppMenu.h"
#include "gfx/UiRenderer.h"

#include <openxr/openxr.h>

#include <string>
#include <vector>

// Owns the OpenXR instance/system/session/swapchain lifecycle and drives a
// VulkanRenderer to draw into each eye's swapchain image. Deliberately
// self-contained (no multi-backend abstraction like hello_xr's
// IGraphicsPlugin/IPlatformPlugin) since this project only ever targets
// Vulkan, on Android (Quest/Frame/Android VR) and PC.
class OpenXrApp
{
public:
    struct InitInfo
    {
        // Android only: pointer to an XrInstanceCreateInfoAndroidKHR to chain
        // onto XrInstanceCreateInfo::next. Left null on PC.
        const void *instanceCreateNext = nullptr;
        // Android only: XR_KHR_android_create_instance must be enabled.
        bool isAndroid = false;
        // Platform implementation for this run (DesktopPlatform/AndroidPlatform)
        // - owned by the caller, must outlive this OpenXrApp.
        Platform *platform = nullptr;
    };

    void Initialize(const InitInfo &info);
    void Shutdown();

    // Pumps the XR event queue and updates internal session-state tracking.
    void PollEvents(bool &exitRenderLoop, bool &requestRestart);

    bool IsSessionRunning() const { return m_sessionRunning; }

    void RenderFrame();

    // Feeds a physical/Bluetooth gamepad's current button state (Android
    // only - see AndroidMain.cpp's HandleInputEvent, which has no polling
    // API for this like desktop's glfwGetGamepadState and instead builds
    // this bitmask up from raw AInputEvents) into ButtonMapper::DeviceGamepad
    // for RenderFrame to pick up next frame. XrInput never populates that
    // slot itself (only the Quest's own Touch controllers - see its class
    // comment), so without this call DeviceGamepad silently stays all-zero
    // on the OpenXR path, even though menu navigation (MenuWidgets.cpp) and
    // the default gameplay bindings (EmulatorButtonMapPage.cpp) already
    // handle it like any other input device.
    void SetGamepadButtonState(uint32_t bits) { m_gamepadButtonState = bits; }

    // Gamepad equivalent of the Touch controllers' dedicated hardware menu
    // button (XrInput::IsMenuButtonPressed) - a physical gamepad has no such
    // button of its own, so AndroidMain.cpp's HandleInputEvent designates
    // one (left stick click) for this. Without it there would be no way to
    // open/close the menu with a gamepad at all.
    void SetGamepadMenuButtonPressed(bool pressed) { m_gamepadMenuButtonPressed = pressed; }

private:
    void CreateInstance(const InitInfo &info);
    void InitializeSystem();
    void InitializeSession();
    void CreateSwapchains();
    // (Re)creates m_menuSwapchain at the active m_menuRenderScale tier -
    // see the definition's doc comment for why it must be sized exactly
    // (full-rect submission) instead of allocated once at the max tier.
    void EnsureMenuSwapchain();
    void UpdateMenuRenderScale();
    // Asks the runtime for its highest display refresh rate (VB judder is
    // finest there - see the definition's doc comment). No-op without
    // XR_FB_display_refresh_rate (e.g. SteamVR).
    void RequestMaxDisplayRefreshRate();
    void HandleSessionStateChanged(const XrEventDataSessionStateChanged &event, bool &exitRenderLoop, bool &requestRestart);
    // Polls the device battery level into m_appMenu's header indicator, at
    // most once a second (Platform::GetBatteryPercent may be a JNI call on
    // Android). No-op where GetBatteryPercent() returns -1 (e.g. desktop),
    // matching how the indicator never draws there.
    void UpdateBatteryPercent(float deltaSeconds);
    // Renders the emulator screen into its two dedicated per-eye quad
    // swapchains and fills out an XrCompositionLayerQuad for each - the
    // emulator always renders both VB eyes packed side-by-side into a single
    // combined frame (see Emulator's class comment), so DrawScreen crops the
    // matching half (Emulator::Eye::Left/Right) into each swapchain
    // separately. Two independent swapchains rather than one shared/cropped
    // one - some runtimes (confirmed: SteamVR) don't handle one swapchain
    // image being referenced by two simultaneous composition layer
    // submissions well (manifested as VK_ERROR_DEVICE_LOST at session sync -
    // likely their Vulkan interop's shared-texture/fence bookkeeping
    // expecting a 1:1 acquire/layer relationship). Returns false (leaving
    // both untouched) if there's nothing to submit yet (e.g. swapchains not
    // created). Fills either the quad or the cylinder pair depending on
    // m_settings.curvedScreen (falling back to the quad if
    // m_cylinderExtAvailable is false) and reports which one via
    // outUsedCylinder so RenderFrame submits the right layer type.
    bool RenderScreenLayer(XrCompositionLayerQuad &leftQuadLayer, XrCompositionLayerQuad &rightQuadLayer,
                           XrCompositionLayerCylinderKHR &leftCylinderLayer, XrCompositionLayerCylinderKHR &rightCylinderLayer,
                           bool &outUsedCylinder);
    // Renders the menu into its own dedicated quad swapchain, positioned a
    // little closer to the viewer than the screen layer so it visibly
    // floats in front of it instead of sitting flush on the same plane.
    bool RenderMenuLayer(XrCompositionLayerQuad &quadLayer);

    struct Swapchain
    {
        XrSwapchain handle{XR_NULL_HANDLE};
        int32_t width{0};
        int32_t height{0};
        uint32_t mipLevels{1};
        std::vector<XrSwapchainImageVulkan2KHR> images;
    };

    XrInstance m_instance{XR_NULL_HANDLE};
    XrSystemId m_systemId{XR_NULL_SYSTEM_ID};
    XrSession m_session{XR_NULL_HANDLE};
    XrSpace m_appSpace{XR_NULL_HANDLE};
    XrSessionState m_sessionState{XR_SESSION_STATE_UNKNOWN};
    bool m_sessionRunning{false};
    bool m_exitRequested{false}; // see AppMenu::IsExitRequested
    bool m_exitNow{false};       // leave the render loop on the next PollEvents
    std::string m_runtimeName;
    // XR_FB_display_refresh_rate was found and enabled at instance creation.
    bool m_refreshRateExtAvailable{false};
    // Steam Frame controller bindings - see XrInput::Initialize.
    bool m_frameControllerExtAvailable{false};
    // XR_KHR_composition_layer_cylinder was found and enabled at instance
    // creation - see RenderScreenLayer.
    bool m_cylinderExtAvailable{false};

    XrViewConfigurationType m_viewConfigType{XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
    std::vector<XrViewConfigurationView> m_configViews;
    std::vector<XrView> m_views;
    std::vector<Swapchain> m_swapchains;
    int64_t m_colorFormat{0};

    // Dedicated swapchains for the emulator screen's quad composition layer,
    // one per eye (see RenderScreenLayer's doc comment for why not one
    // shared/cropped swapchain) - the OpenXR equivalent of the old VrApi
    // ovrLayerCylinder2 used to show the emulator screen outside the main
    // eye-buffer projection layer. Each sized to half the emulator's
    // (side-by-side, both eyes) screen width at Emulator::kScale (falling
    // back to AppMenu::kMenuWidth/kMenuHeight if no screen is loaded) so
    // they render at 1:1 pixel resolution instead of being up/downscaled.
    Swapchain m_screenSwapchainLeft;
    Swapchain m_screenSwapchainRight;
    // Dedicated swapchain for the menu's own quad composition layer -
    // separate from the screen so the menu can be positioned at its own
    // depth (see RenderMenuLayer) instead of being baked into the same
    // texture/plane as the screen. Sized exactly to the active PPD-derived
    // tier and recreated when the tier changes (see EnsureMenuSwapchain). It
    // is cleared to transparent so the compositor blends through to the
    // screen.
    Swapchain m_menuSwapchain;
    // Integer supersampling tier selected from the headset's recommended
    // pixels-per-degree and the menu quad's current angular size.
    int32_t m_menuRenderScale{2};

    VulkanRenderer m_renderer;
    UiRenderer m_uiRenderer;
    XrInput m_input;
    Platform *m_platform = nullptr;
    Emulator m_emulator;
    AppMenu m_appMenu;
    AppSettings m_settings;
    // Set by RenderFrame right before RenderScreenLayer/RenderMenuLayer, from
    // xrLocateViews' output - only valid (m_headPoseValid true) on frames
    // where the runtime actually located fresh view poses (see RenderFrame's
    // posesValid check). Used for FollowHeadMode::Instant's head-locked
    // orientation - see ComputeScreenOrientation in OpenXrApp.cpp.
    XrQuaternionf m_headOrientation{0.0f, 0.0f, 0.0f, 1.0f};
    // FollowHeadMode::Smooth's gradually-chasing orientation - slerped
    // toward m_headOrientation every frame regardless of the active mode
    // (see RenderFrame), so it's never stale when the user switches into
    // Smooth mode.
    XrQuaternionf m_smoothedHeadOrientation{0.0f, 0.0f, 0.0f, 1.0f};
    bool m_headPoseValid{false};
    uint32_t m_buttonStates[3]{};
    uint32_t m_lastButtonStates[3]{};
    // Edge detection for the left controller's menu button toggling
    // m_appMenu open/closed (see XrInput::IsMenuButtonPressed) - a held
    // button shouldn't toggle every frame.
    bool m_lastMenuButtonPressed{false};
    // Seconds since the last battery poll - see UpdateBatteryPercent.
    float m_batteryPollSeconds{0.0f};
    // Latest physical-gamepad bitmask from SetGamepadButtonState - merged
    // into m_buttonStates[DeviceGamepad] each frame in RenderFrame.
    uint32_t m_gamepadButtonState{0};
    // Latest state from SetGamepadMenuButtonPressed - OR'd with
    // XrInput::IsMenuButtonPressed() each frame in RenderFrame.
    bool m_gamepadMenuButtonPressed{false};
};
