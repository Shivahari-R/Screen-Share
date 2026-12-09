#include "InputInjector.h"
#include <unordered_map>

// Lightweight JSON parsing or fallback if nlohmann/json is included
#if __has_include(<nlohmann/json.hpp>)
#include <nlohmann/json.hpp>
using json = nlohmann::json;
#endif

namespace rendu {

InputInjector::InputInjector() = default;
InputInjector::~InputInjector() = default;

InputInjector::KeyMapping InputInjector::ResolveDomCode(const std::string& code) {
    static const std::unordered_map<std::string, KeyMapping> s_map = {
        // Letters
        { "KeyA", { 0x1E, false, 'A' } }, { "KeyB", { 0x30, false, 'B' } },
        { "KeyC", { 0x2E, false, 'C' } }, { "KeyD", { 0x20, false, 'D' } },
        { "KeyE", { 0x12, false, 'E' } }, { "KeyF", { 0x21, false, 'F' } },
        { "KeyG", { 0x22, false, 'G' } }, { "KeyH", { 0x23, false, 'H' } },
        { "KeyI", { 0x17, false, 'I' } }, { "KeyJ", { 0x24, false, 'J' } },
        { "KeyK", { 0x25, false, 'K' } }, { "KeyL", { 0x26, false, 'L' } },
        { "KeyM", { 0x32, false, 'M' } }, { "KeyN", { 0x31, false, 'N' } },
        { "KeyO", { 0x18, false, 'O' } }, { "KeyP", { 0x19, false, 'P' } },
        { "KeyQ", { 0x10, false, 'Q' } }, { "KeyR", { 0x13, false, 'R' } },
        { "KeyS", { 0x1F, false, 'S' } }, { "KeyT", { 0x14, false, 'T' } },
        { "KeyU", { 0x16, false, 'U' } }, { "KeyV", { 0x2F, false, 'V' } },
        { "KeyW", { 0x11, false, 'W' } }, { "KeyX", { 0x2D, false, 'X' } },
        { "KeyY", { 0x15, false, 'Y' } }, { "KeyZ", { 0x2C, false, 'Z' } },

        // Digits
        { "Digit1", { 0x02, false, '1' } }, { "Digit2", { 0x03, false, '2' } },
        { "Digit3", { 0x04, false, '3' } }, { "Digit4", { 0x05, false, '4' } },
        { "Digit5", { 0x06, false, '5' } }, { "Digit6", { 0x07, false, '6' } },
        { "Digit7", { 0x08, false, '7' } }, { "Digit8", { 0x09, false, '8' } },
        { "Digit9", { 0x0A, false, '9' } }, { "Digit0", { 0x0B, false, '0' } },

        // Controls & symbols
        { "Enter",        { 0x1C, false, VK_RETURN } },
        { "Escape",       { 0x01, false, VK_ESCAPE } },
        { "Backspace",    { 0x0E, false, VK_BACK } },
        { "Tab",          { 0x0F, false, VK_TAB } },
        { "Space",        { 0x39, false, VK_SPACE } },
        { "Minus",        { 0x0C, false, VK_OEM_MINUS } },
        { "Equal",        { 0x0D, false, VK_OEM_PLUS } },
        { "BracketLeft",  { 0x1A, false, VK_OEM_4 } },
        { "BracketRight", { 0x1B, false, VK_OEM_6 } },
        { "Backslash",    { 0x2B, false, VK_OEM_5 } },
        { "Semicolon",    { 0x27, false, VK_OEM_1 } },
        { "Quote",        { 0x28, false, VK_OEM_7 } },
        { "Backquote",    { 0x29, false, VK_OEM_3 } },
        { "Comma",        { 0x33, false, VK_OEM_COMMA } },
        { "Period",       { 0x34, false, VK_OEM_PERIOD } },
        { "Slash",        { 0x35, false, VK_OEM_2 } },
        { "CapsLock",     { 0x3A, false, VK_CAPITAL } },

        // Modifiers
        { "ShiftLeft",    { 0x2A, false, VK_LSHIFT } },
        { "ShiftRight",   { 0x36, false, VK_RSHIFT } },
        { "ControlLeft",  { 0x1D, false, VK_LCONTROL } },
        { "ControlRight", { 0x1D, true,  VK_RCONTROL } },
        { "AltLeft",      { 0x38, false, VK_LMENU } },
        { "AltRight",     { 0x38, true,  VK_RMENU } },
        { "MetaLeft",     { 0x5B, true,  VK_LWIN } },
        { "MetaRight",    { 0x5C, true,  VK_RWIN } },

        // Navigation
        { "ArrowUp",      { 0x48, true, VK_UP } },
        { "ArrowDown",    { 0x50, true, VK_DOWN } },
        { "ArrowLeft",    { 0x4B, true, VK_LEFT } },
        { "ArrowRight",   { 0x4D, true, VK_RIGHT } },
        { "Insert",       { 0x52, true, VK_INSERT } },
        { "Delete",       { 0x53, true, VK_DELETE } },
        { "Home",         { 0x47, true, VK_HOME } },
        { "End",          { 0x4F, true, VK_END } },
        { "PageUp",       { 0x49, true, VK_PRIOR } },
        { "PageDown",     { 0x51, true, VK_NEXT } },

        // Function keys
        { "F1",  { 0x3B, false, VK_F1 } },  { "F2",  { 0x3C, false, VK_F2 } },
        { "F3",  { 0x3D, false, VK_F3 } },  { "F4",  { 0x3E, false, VK_F4 } },
        { "F5",  { 0x3F, false, VK_F5 } },  { "F6",  { 0x40, false, VK_F6 } },
        { "F7",  { 0x41, false, VK_F7 } },  { "F8",  { 0x42, false, VK_F8 } },
        { "F9",  { 0x43, false, VK_F9 } },  { "F10", { 0x44, false, VK_F10 } },
        { "F11", { 0x57, false, VK_F11 } }, { "F12", { 0x58, false, VK_F12 } },

        // Numpad & System keys
        { "NumLock",        { 0x45, true,  VK_NUMLOCK } },
        { "ScrollLock",     { 0x46, false, VK_SCROLL } },
        { "PrintScreen",    { 0x37, true,  VK_SNAPSHOT } },
        { "ContextMenu",    { 0x5D, true,  VK_APPS } },
        { "IntlBackslash",  { 0x56, false, VK_OEM_102 } },
        { "Numpad0",        { 0x52, false, VK_NUMPAD0 } },
        { "Numpad1",        { 0x4F, false, VK_NUMPAD1 } },
        { "Numpad2",        { 0x50, false, VK_NUMPAD2 } },
        { "Numpad3",        { 0x51, false, VK_NUMPAD3 } },
        { "Numpad4",        { 0x4B, false, VK_NUMPAD4 } },
        { "Numpad5",        { 0x4C, false, VK_NUMPAD5 } },
        { "Numpad6",        { 0x4D, false, VK_NUMPAD6 } },
        { "Numpad7",        { 0x47, false, VK_NUMPAD7 } },
        { "Numpad8",        { 0x48, false, VK_NUMPAD8 } },
        { "Numpad9",        { 0x49, false, VK_NUMPAD9 } },
        { "NumpadDecimal",  { 0x53, false, VK_DECIMAL } },
        { "NumpadDivide",   { 0x35, true,  VK_DIVIDE } },
        { "NumpadMultiply", { 0x37, false, VK_MULTIPLY } },
        { "NumpadSubtract", { 0x4A, false, VK_SUBTRACT } },
        { "NumpadAdd",      { 0x4E, false, VK_ADD } },
        { "NumpadEnter",    { 0x1C, true,  VK_RETURN } },
    };

    auto it = s_map.find(code);
    if (it != s_map.end()) {
        return it->second;
    }

    // Dynamic fallback
    KeyMapping fallback{};
    return fallback;
}

void InputInjector::InjectMouseMove(double normX, double normY) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast<LONG>(std::clamp(normX, 0.0, 1.0) * 65535.0);
    input.mi.dy = static_cast<LONG>(std::clamp(normY, 0.0, 1.0) * 65535.0);
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::InjectMouseButton(int button, bool isDown, double normX, double normY) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast<LONG>(std::clamp(normX, 0.0, 1.0) * 65535.0);
    input.mi.dy = static_cast<LONG>(std::clamp(normY, 0.0, 1.0) * 65535.0);
    input.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

    switch (button) {
    case 0: // Left
        input.mi.dwFlags |= (isDown ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
        break;
    case 1: // Middle
        input.mi.dwFlags |= (isDown ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP);
        break;
    case 2: // Right
        input.mi.dwFlags |= (isDown ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
        break;
    case 3: // XButton 1
        input.mi.dwFlags |= (isDown ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP);
        input.mi.mouseData = XBUTTON1;
        break;
    case 4: // XButton 2
        input.mi.dwFlags |= (isDown ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP);
        input.mi.mouseData = XBUTTON2;
        break;
    default:
        return;
    }

    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::InjectMouseWheel(int deltaX, int deltaY) {
    if (deltaY != 0) {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_WHEEL;
        input.mi.mouseData = static_cast<DWORD>(deltaY);
        SendInput(1, &input, sizeof(INPUT));
    }
    if (deltaX != 0) {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_HWHEEL;
        input.mi.mouseData = static_cast<DWORD>(deltaX);
        SendInput(1, &input, sizeof(INPUT));
    }
}

void InputInjector::InjectKeyEvent(const std::string& code, bool isDown) {
    KeyMapping km = ResolveDomCode(code);
    if (km.scanCode == 0 && km.vkCode == 0) {
        return;
    }

    INPUT input{};
    input.type = INPUT_KEYBOARD;

    if (km.scanCode != 0) {
        input.ki.wVk = 0;
        input.ki.wScan = km.scanCode;
        input.ki.dwFlags = KEYEVENTF_SCANCODE;
        if (km.isExtended) {
            input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        }
    } else {
        input.ki.wVk = km.vkCode;
        input.ki.wScan = 0;
        input.ki.dwFlags = 0;
    }

    if (!isDown) {
        input.ki.dwFlags |= KEYEVENTF_KEYUP;
    }

    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::InjectText(const std::string& utf8Text) {
    if (utf8Text.empty()) return;

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), nullptr, 0);
    if (wlen <= 0) return;

    std::wstring wstr(wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), wstr.data(), wlen);

    std::vector<INPUT> inputs;
    inputs.reserve(wstr.size() * 2);

    for (wchar_t ch : wstr) {
        if (ch == L'\n') {
            INPUT down{};
            down.type = INPUT_KEYBOARD;
            down.ki.wScan = 0x1C;
            down.ki.dwFlags = KEYEVENTF_SCANCODE;
            INPUT up = down;
            up.ki.dwFlags |= KEYEVENTF_KEYUP;
            inputs.push_back(down);
            inputs.push_back(up);
            continue;
        }
        INPUT down{};
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = 0;
        down.ki.wScan = static_cast<WORD>(ch);
        down.ki.dwFlags = KEYEVENTF_UNICODE;

        INPUT up = down;
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;

        inputs.push_back(down);
        inputs.push_back(up);
    }

    if (!inputs.empty()) {
        SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
    }
}

bool InputInjector::ProcessInputPacket(const std::string& jsonString) {
    try {
#if __has_include(<nlohmann/json.hpp>)
        auto j = json::parse(jsonString);
        std::string type = j.value("type", "");

        if (type == "mousemove") {
            double x = j.value("x", 0.0);
            double y = j.value("y", 0.0);
            InjectMouseMove(x, y);
            return true;
        } else if (type == "mousedown") {
            int button = j.value("button", 0);
            double x = j.value("x", 0.0);
            double y = j.value("y", 0.0);
            InjectMouseButton(button, true, x, y);
            return true;
        } else if (type == "mouseup") {
            int button = j.value("button", 0);
            double x = j.value("x", 0.0);
            double y = j.value("y", 0.0);
            InjectMouseButton(button, false, x, y);
            return true;
        } else if (type == "wheel") {
            int dx = j.value("deltaX", 0);
            int dy = j.value("deltaY", 0);
            InjectMouseWheel(dx, dy);
            return true;
        } else if (type == "keydown") {
            std::string code = j.value("code", "");
            InjectKeyEvent(code, true);
            return true;
        } else if (type == "keyup") {
            std::string code = j.value("code", "");
            InjectKeyEvent(code, false);
            return true;
        } else if (type == "text") {
            std::string text = j.value("text", "");
            InjectText(text);
            return true;
        }
#endif
    } catch (...) {
        // Drop malformed input gracefully
    }
    return false;
}

} // namespace rendu

