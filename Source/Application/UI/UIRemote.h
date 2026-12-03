#pragma once

#include <string>
#include <vector>

namespace SasamiEngine::Application::UI::Remote
{
    // Remote UI: the panel UI written out as JSON, so a browser (RemoteView) can build the same parts
    // and edit them. While it is on, UIPanelRegistry runs every tab of every panel once per frame in
    // "capture" mode: the UI parts (UIParts.h, UIVolume.h, ...) then draw nothing and instead append
    // themselves to the frame's JSON. An edit sent from the browser is held until that part is built
    // again and is then returned from the part as if the user had changed it, so the app code that
    // reacts to the part does not change. Raw ImGui:: calls are not captured: move them to UI parts.
    //
    // JSON: {"frame":N,"panels":[{"name":..,"category":..,"tabs":[{"label":..,"parts":[part...]}]}]}
    //   part: {"id":"panel/tab/label","kind":..,"label":..,  value fields by kind}
    //   kinds: slider / angle (radians) / drag / vector / color  -> "value":[floats], "min", "max", "format"
    //          int / intdrag -> "value":int, "min", "max";  combo -> "value":index, "options":[..]
    //          check -> "value":bool;  radio / selectable -> "value":bool (set = click)
    //          button;  text / disabled / separator / section / tab (structure, read-only)
    // ids are "panel/tab/label" (label with its ##suffix); a repeated id within one tab gets "#2", "#3".

    // Turning it on also asks for the view to be maximized, so the captured panels are not drawn
    // into the image (only the 3D view and its Scene / Game tabs remain); off restores the layout.
    void SetEnabled(bool enabled);
    bool IsEnabled();

    // Inside UIPanelRegistry's capture pass.
    bool IsCapturing();
    void BeginCapture();
    void BeginPanel(const std::string& name, const std::string& category);
    void BeginTab(const std::string& label);
    void EndCapture();

    // The JSON of the last complete capture ("" before the first one).
    std::string LastJson();
    // Queues an edit for part `id`; applied the next time the part is built. value: numbers separated
    // by spaces or commas ("1.5", "0.2 0.4 1"), 0/1/true/false for check, anything for a click.
    // False when `id` was not in the last capture.
    bool QueueEdit(const std::string& id, const std::string& value);

    // For the parts. Each returns false when not capturing (the part then draws itself with ImGui).
    // When capturing it records the part and returns true; `edited` tells whether a queued edit was
    // applied to the value (or, for buttons / radios, that it was clicked).
    bool Floats(const char* kind, const char* label, float* values, int count, float min, float max,
                const char* format, bool& edited);
    bool Int(const char* kind, const char* label, int* value, int min, int max, bool& edited);
    bool Choice(const char* label, int* index, const std::vector<std::string>& options, bool& edited);
    bool Bool(const char* kind, const char* label, bool* value, bool& edited);
    bool Click(const char* kind, const char* label, bool selected, bool& clicked);
    bool Info(const char* kind, const std::string& text);
}
namespace SasamiEngine { using namespace Application; }
