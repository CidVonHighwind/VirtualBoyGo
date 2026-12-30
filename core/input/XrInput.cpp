#include "input/XrInput.h"

#include "input/ButtonMapping.h"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>

namespace
{

    void CheckXr(XrResult result, const char *what)
    {
        if (XR_FAILED(result))
        {
            throw std::runtime_error(std::string("OpenXR call failed: ") + what + " (" + std::to_string(result) + ")");
        }
    }

    constexpr float kThumbstickDeadzone = 0.5f;

    // The Frame's d-pad doubles as the left stick: the generic bit navigates
    // menus, the stick bit is what gameplay bindings use (see Sync()).
    struct DpadDirection
    {
        const char *actionName;
        const char *localizedName;
        const char *path;
        uint32_t menuButton;
        uint32_t stickButton;
    };
    constexpr DpadDirection kDpadDirections[] = {
        {"dpad_up", "D-Pad Up", "/user/hand/left/input/dpad_up/click", ButtonMapper::EmuButton_Up,
         ButtonMapper::EmuButton_LeftStickUp},
        {"dpad_down", "D-Pad Down", "/user/hand/left/input/dpad_down/click", ButtonMapper::EmuButton_Down,
         ButtonMapper::EmuButton_LeftStickDown},
        {"dpad_left", "D-Pad Left", "/user/hand/left/input/dpad_left/click", ButtonMapper::EmuButton_Left,
         ButtonMapper::EmuButton_LeftStickLeft},
        {"dpad_right", "D-Pad Right", "/user/hand/left/input/dpad_right/click", ButtonMapper::EmuButton_Right,
         ButtonMapper::EmuButton_LeftStickRight},
    };

} // namespace

void XrInput::Initialize(XrInstance instance, XrSession session, bool frameControllerExtEnabled)
{
    m_instance = instance;

    CheckXr(xrStringToPath(instance, "/user/hand/left", &m_leftHandPath), "xrStringToPath (left)");
    CheckXr(xrStringToPath(instance, "/user/hand/right", &m_rightHandPath), "xrStringToPath (right)");
    const XrPath subactionPaths[] = {m_leftHandPath, m_rightHandPath};

    XrActionSetCreateInfo actionSetInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strncpy(actionSetInfo.actionSetName, "menu_input", XR_MAX_ACTION_SET_NAME_SIZE - 1);
    std::strncpy(actionSetInfo.localizedActionSetName, "Menu Input", XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    CheckXr(xrCreateActionSet(instance, &actionSetInfo, &m_actionSet), "xrCreateActionSet");

    auto createAction = [&](const char *name, const char *localizedName, XrActionType type, bool bothHands) -> XrAction
    {
        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        std::strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
        std::strncpy(info.localizedActionName, localizedName, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        info.actionType = type;
        if (bothHands)
        {
            info.countSubactionPaths = 2;
            info.subactionPaths = subactionPaths;
        }
        XrAction action = XR_NULL_HANDLE;
        CheckXr(xrCreateAction(m_actionSet, &info, &action), "xrCreateAction");
        return action;
    };

    m_thumbstickAction = createAction("thumbstick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
    m_aClickAction = createAction("a_click", "A Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    m_bClickAction = createAction("b_click", "B Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    m_xClickAction = createAction("x_click", "X Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    m_yClickAction = createAction("y_click", "Y Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    m_triggerAction = createAction("trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT, true);
    m_menuClickAction = createAction("menu_click", "Menu Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    m_thumbstickClickAction = createAction("thumbstick_click", "Left Stick Click", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    if (frameControllerExtEnabled)
    {
        for (size_t i = 0; i < std::size(kDpadDirections); ++i)
            m_dpadActions[i] = createAction(kDpadDirections[i].actionName, kDpadDirections[i].localizedName,
                                            XR_ACTION_TYPE_BOOLEAN_INPUT, false);
        m_bumperAction = createAction("bumper", "Bumper", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
    }

    auto path = [&](const char *p)
    {
        XrPath result;
        CheckXr(xrStringToPath(instance, p, &result), "xrStringToPath");
        return result;
    };

    XrActionSuggestedBinding bindings[] = {
        {m_thumbstickAction, path("/user/hand/left/input/thumbstick")},
        {m_thumbstickAction, path("/user/hand/right/input/thumbstick")},
        {m_aClickAction, path("/user/hand/right/input/a/click")},
        {m_bClickAction, path("/user/hand/right/input/b/click")},
        // Touch's left controller has X/Y where the right has A/B.
        {m_xClickAction, path("/user/hand/left/input/x/click")},
        {m_yClickAction, path("/user/hand/left/input/y/click")},
        // Index trigger, analog - thresholded to a bool in Sync(). No
        // dedicated /click sub-path for this input on touch_controller.
        {m_triggerAction, path("/user/hand/left/input/trigger/value")},
        {m_triggerAction, path("/user/hand/right/input/trigger/value")},
        // Left controller's dedicated menu button - Touch controllers only
        // have this on the left hand. Runtimes remapping this profile onto
        // other controllers may route it elsewhere (SteamVR exposes it as
        // left X+Y on PSVR2 Sense, since it keeps the physical button), so
        // left stick click doubles as a menu toggle.
        {m_menuClickAction, path("/user/hand/left/input/menu/click")},
        {m_thumbstickClickAction, path("/user/hand/left/input/thumbstick/click")},
    };

    XrPath profilePath;
    CheckXr(xrStringToPath(instance, "/interaction_profiles/oculus/touch_controller", &profilePath),
            "xrStringToPath (profile)");

    XrInteractionProfileSuggestedBinding suggestedBindings{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggestedBindings.interactionProfile = profilePath;
    suggestedBindings.suggestedBindings = bindings;
    suggestedBindings.countSuggestedBindings = static_cast<uint32_t>(std::size(bindings));
    CheckXr(xrSuggestInteractionProfileBindings(instance, &suggestedBindings), "xrSuggestInteractionProfileBindings");

    if (frameControllerExtEnabled)
    {
        // A/B/X/Y all sit on the Frame's right controller, with a d-pad on
        // the left. Same actions as Touch, so default and saved button
        // mappings work unchanged.
        const XrActionSuggestedBinding frameBindings[] = {
            {m_thumbstickAction, path("/user/hand/left/input/thumbstick")},
            {m_thumbstickAction, path("/user/hand/right/input/thumbstick")},
            {m_aClickAction, path("/user/hand/right/input/a/click")},
            {m_bClickAction, path("/user/hand/right/input/b/click")},
            {m_xClickAction, path("/user/hand/right/input/x/click")},
            {m_yClickAction, path("/user/hand/right/input/y/click")},
            {m_triggerAction, path("/user/hand/left/input/trigger/value")},
            {m_triggerAction, path("/user/hand/right/input/trigger/value")},
            {m_bumperAction, path("/user/hand/left/input/bumper/click")},
            {m_bumperAction, path("/user/hand/right/input/bumper/click")},
            {m_menuClickAction, path("/user/hand/left/input/view/click")},
            {m_menuClickAction, path("/user/hand/right/input/menu/click")},
            {m_thumbstickClickAction, path("/user/hand/left/input/thumbstick/click")},
            {m_dpadActions[0], path(kDpadDirections[0].path)},
            {m_dpadActions[1], path(kDpadDirections[1].path)},
            {m_dpadActions[2], path(kDpadDirections[2].path)},
            {m_dpadActions[3], path(kDpadDirections[3].path)},
        };
        suggestedBindings.interactionProfile = path("/interaction_profiles/valve/frame_controller_valve");
        suggestedBindings.suggestedBindings = frameBindings;
        suggestedBindings.countSuggestedBindings = static_cast<uint32_t>(std::size(frameBindings));
        // Not fatal: SteamVR remaps the Touch bindings above if this fails.
        const XrResult result = xrSuggestInteractionProfileBindings(instance, &suggestedBindings);
        if (XR_FAILED(result))
            std::fprintf(stderr, "[OpenXR] Steam Frame controller bindings rejected (%d)\n", result);
    }

    XrSessionActionSetsAttachInfo attachInfo{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attachInfo.countActionSets = 1;
    attachInfo.actionSets = &m_actionSet;
    CheckXr(xrAttachSessionActionSets(session, &attachInfo), "xrAttachSessionActionSets");
}

void XrInput::Shutdown()
{
    if (m_actionSet != XR_NULL_HANDLE)
    {
        xrDestroyActionSet(m_actionSet);
        m_actionSet = XR_NULL_HANDLE;
    }
}

void XrInput::Sync(XrSession session)
{
    m_buttonStates[ButtonMapper::DeviceGamepad] = 0;
    m_buttonStates[ButtonMapper::DeviceLeftTouch] = 0;
    m_buttonStates[ButtonMapper::DeviceRightTouch] = 0;

    XrActiveActionSet activeActionSet{m_actionSet, XR_NULL_PATH};
    XrActionsSyncInfo syncInfo{XR_TYPE_ACTIONS_SYNC_INFO};
    syncInfo.countActiveActionSets = 1;
    syncInfo.activeActionSets = &activeActionSet;
    // Not fatal if this fails (e.g. session not focused yet) - just means
    // button states won't update this frame.
    if (XR_FAILED(xrSyncActions(session, &syncInfo)))
    {
        return;
    }

    struct HandInfo
    {
        XrPath path;
        int deviceSlot;
    };
    const HandInfo hands[] = {
        {m_leftHandPath, ButtonMapper::DeviceLeftTouch},
        {m_rightHandPath, ButtonMapper::DeviceRightTouch},
    };

    m_rightThumbstick = {0.0f, 0.0f};
    m_leftThumbstick = {0.0f, 0.0f};
    for (const HandInfo &hand : hands)
    {
        XrActionStateGetInfo stickGetInfo{XR_TYPE_ACTION_STATE_GET_INFO};
        stickGetInfo.action = m_thumbstickAction;
        stickGetInfo.subactionPath = hand.path;

        XrActionStateVector2f stickState{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(xrGetActionStateVector2f(session, &stickGetInfo, &stickState)) && stickState.isActive)
        {
            uint32_t &bits = m_buttonStates[hand.deviceSlot];
            if (stickState.currentState.y > kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Up];
            if (stickState.currentState.y < -kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Down];
            if (stickState.currentState.x < -kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Left];
            if (stickState.currentState.x > kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Right];
            // Also set hand-specific Left/RightStick bits (distinct from the
            // generic Up/Down/Left/Right above, which both hands share for
            // menu navigation) - these are what AppSettings::vbButtons'
            // default bindings point at, so the two VB D-pads (left
            // controller -> Left D-pad, right controller -> Right D-pad) can
            // be told apart via ButtonMapper::TranslateToVBBitmask.
            const bool isLeftHand = hand.deviceSlot == ButtonMapper::DeviceLeftTouch;
            const uint32_t upBit = isLeftHand ? ButtonMapper::EmuButton_LeftStickUp : ButtonMapper::EmuButton_RightStickUp;
            const uint32_t downBit = isLeftHand ? ButtonMapper::EmuButton_LeftStickDown : ButtonMapper::EmuButton_RightStickDown;
            const uint32_t leftBit = isLeftHand ? ButtonMapper::EmuButton_LeftStickLeft : ButtonMapper::EmuButton_RightStickLeft;
            const uint32_t rightBit = isLeftHand ? ButtonMapper::EmuButton_LeftStickRight : ButtonMapper::EmuButton_RightStickRight;
            if (stickState.currentState.y > kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[upBit];
            if (stickState.currentState.y < -kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[downBit];
            if (stickState.currentState.x < -kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[leftBit];
            if (stickState.currentState.x > kThumbstickDeadzone)
                bits |= ButtonMapper::ButtonMapping[rightBit];
            if (hand.deviceSlot == ButtonMapper::DeviceRightTouch)
                m_rightThumbstick = stickState.currentState;
            else
                m_leftThumbstick = stickState.currentState;
        }
    }

    constexpr float kTriggerThreshold = 0.5f;
    auto readTrigger = [&](XrPath handPath)
    {
        XrActionStateGetInfo getInfo{XR_TYPE_ACTION_STATE_GET_INFO};
        getInfo.action = m_triggerAction;
        getInfo.subactionPath = handPath;
        XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
        return XR_SUCCEEDED(xrGetActionStateFloat(session, &getInfo, &state)) && state.isActive &&
               state.currentState > kTriggerThreshold;
    };
    m_leftTriggerPressed = readTrigger(m_leftHandPath);
    m_rightTriggerPressed = readTrigger(m_rightHandPath);
    // Also feed buttonStates (see the thumbstick block above's doc comment) -
    // AppSettings::vbButtons' default L/R bindings point at this bit on the
    // matching hand's device slot.
    if (m_leftTriggerPressed)
        m_buttonStates[ButtonMapper::DeviceLeftTouch] |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Trigger];
    if (m_rightTriggerPressed)
        m_buttonStates[ButtonMapper::DeviceRightTouch] |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Trigger];

    auto readClick = [&](XrAction action, uint32_t emuButton)
    {
        XrActionStateGetInfo getInfo{XR_TYPE_ACTION_STATE_GET_INFO};
        getInfo.action = action;
        getInfo.subactionPath = XR_NULL_PATH;

        XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
        if (XR_SUCCEEDED(xrGetActionStateBoolean(session, &getInfo, &state)) && state.isActive && state.currentState)
        {
            m_buttonStates[ButtonMapper::DeviceRightTouch] |= ButtonMapper::ButtonMapping[emuButton];
            return true;
        }
        return false;
    };

    m_aPressed = readClick(m_aClickAction, ButtonMapper::EmuButton_A);
    m_bPressed = readClick(m_bClickAction, ButtonMapper::EmuButton_B);

    // X/Y have no menu-navigation meaning (unlike A/B), so these don't touch
    // m_buttonStates - just the raw gameplay-mapping state.
    auto readRawBool = [&](XrAction action, XrPath handPath = XR_NULL_PATH)
    {
        XrActionStateGetInfo getInfo{XR_TYPE_ACTION_STATE_GET_INFO};
        getInfo.action = action;
        getInfo.subactionPath = handPath;
        XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
        return XR_SUCCEEDED(xrGetActionStateBoolean(session, &getInfo, &state)) && state.isActive && state.currentState;
    };
    m_xPressed = readRawBool(m_xClickAction);
    m_yPressed = readRawBool(m_yClickAction);
    // Also feed buttonStates (see the thumbstick block above's doc comment) -
    // AppSettings::vbButtons' default Select/Start bindings point at these.
    if (m_xPressed)
        m_buttonStates[ButtonMapper::DeviceLeftTouch] |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_X];
    if (m_yPressed)
        m_buttonStates[ButtonMapper::DeviceLeftTouch] |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_Y];

    if (m_bumperAction != XR_NULL_HANDLE)
    {
        uint32_t &leftBits = m_buttonStates[ButtonMapper::DeviceLeftTouch];
        for (size_t i = 0; i < std::size(kDpadDirections); ++i)
        {
            if (readRawBool(m_dpadActions[i]))
                leftBits |= ButtonMapper::ButtonMapping[kDpadDirections[i].menuButton] |
                            ButtonMapper::ButtonMapping[kDpadDirections[i].stickButton];
        }
        // Unbound by default, but available in the button mapping menu.
        if (readRawBool(m_bumperAction, m_leftHandPath))
            leftBits |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_LShoulder];
        if (readRawBool(m_bumperAction, m_rightHandPath))
            m_buttonStates[ButtonMapper::DeviceRightTouch] |= ButtonMapper::ButtonMapping[ButtonMapper::EmuButton_RShoulder];
    }

    // Left stick click is a second, always-available way in - runtimes are
    // free to keep the physical menu button for themselves (SteamVR does),
    // which would otherwise leave no way to open the menu at all.
    m_menuButtonPressed = readRawBool(m_menuClickAction) || readRawBool(m_thumbstickClickAction);
}

void XrInput::GetButtonStates(uint32_t buttonStates[3]) const
{
    buttonStates[0] = m_buttonStates[0];
    buttonStates[1] = m_buttonStates[1];
    buttonStates[2] = m_buttonStates[2];
}
