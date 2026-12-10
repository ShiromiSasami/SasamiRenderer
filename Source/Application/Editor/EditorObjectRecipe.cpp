#include "Application/Editor/EditorObjectRecipe.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"

namespace SasamiEngine::inline Application::Editor
{
    bool EditorObjectRecipe::Capture(const ApplicationCore& app, EditorObjectKind kind, const SObject* object,
                                     EditorObjectRecipe& out)
    {
        if (object == nullptr)
        {
            return false;
        }
        switch (kind)
        {
        case EditorObjectKind::PointLight:
        case EditorObjectKind::SpotLight:
        case EditorObjectKind::Camera:
            out.modelPath.clear();
            break;
        case EditorObjectKind::StaticModel:
        {
            const StaticModel* model = static_cast<const StaticModel*>(object);
            if (model->GetModelPath().empty())
            {
                return false;
            }
            out.modelPath = model->GetModelPath();
            out.modelFormat = model->GetModelFormat();
            break;
        }
        default:
            return false;
        }
        out.kind = kind;
        out.stateObject = object;
        out.state.CaptureObject(app, kind, object);
        return true;
    }
}
