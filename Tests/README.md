# Tests

| Layer | Unit | E2E |
|---|---|---|
| Common | [Common/Unit](Common/Unit) | [Common/E2E](Common/E2E) |
| Renderer | [Renderer/Unit](Renderer/Unit) | [Renderer/E2E](Renderer/E2E) |
| Application | [Application/Unit](Application/Unit) | [Application/E2E](Application/E2E) |

Place focused tests for individual types and functions in Unit, and tests that exercise a complete path through the layer's public entry points in E2E. Within either directory, use the feature name when grouping multiple tests, for example Common/Unit/JobSystem or Renderer/E2E/Capture.

The directories are ready for test sources. Existing renderer smoke tests continue to run through Source/NativeTools/Debug/test-cli.ps1.
