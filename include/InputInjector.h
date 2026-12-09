#pragma once

#include "Common.h"

namespace rendu {

class InputInjector {
public:
    InputInjector();
    ~InputInjector();

    InputInjector(const InputInjector&) = delete;
    InputInjector& operator=(const InputInjector&) = delete;

    // Parses a JSON packet received over the WebRTC "input" DataChannel and injects
    // the synthesized mouse or keyboard event into the Windows desktop session.
    bool ProcessInputPacket(const std::string& jsonString);

    // Direct programmatic injection methods
    void InjectMouseMove(double normX, double normY);
    void InjectMouseButton(int button, bool isDown, double normX, double normY);
    void InjectMouseWheel(int deltaX, int deltaY);
    void InjectKeyEvent(const std::string& code, bool isDown);
    void InjectText(const std::string& utf8Text);

private:
    struct KeyMapping {
        WORD scanCode = 0;
        bool isExtended = false;
        WORD vkCode = 0;
    };

    static KeyMapping ResolveDomCode(const std::string& code);
};

} // namespace rendu

