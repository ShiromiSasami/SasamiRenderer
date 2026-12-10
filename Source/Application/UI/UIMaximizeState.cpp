#include "UIMaximizeState.h"

namespace SasamiEngine::inline Application::UI
{
    int RunMaximizeStateSelfTest(int& checks)
    {
        int failures = 0;
        auto expect = [&](bool condition) {
            ++checks;
            if (!condition)
            {
                ++failures;
            }
        };

        MaximizeState state;
        expect(!state.IsActive() && !state.IsView());
        state.Toggle(MaximizeState::VIEW);
        expect(!state.IsActive());                       // not before Apply
        state.Apply();
        expect(state.IsActive() && state.IsView() && !state.IsPanel(MaximizeState::VIEW));
        state.Toggle(MaximizeState::VIEW);
        state.Apply();
        expect(!state.IsActive());                       // the same target again restores
        state.Toggle("Details");
        state.Apply();
        expect(state.IsPanel("Details") && !state.IsPanel("Fluid") && !state.IsView());
        state.Toggle("Fluid");
        state.Apply();
        expect(state.IsPanel("Fluid"));                  // another target switches, it does not restore
        state.Restore();
        expect(state.IsPanel("Fluid") && state.Pending().empty());
        state.Apply();
        expect(!state.IsActive() && state.Current().empty());
        return failures;
    }
}
