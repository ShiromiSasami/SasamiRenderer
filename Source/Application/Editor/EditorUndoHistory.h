#pragma once

#include "Application/Editor/EditorObjectRecipe.h"
#include "Application/Editor/EditorSceneSnapshot.h"

#include <cstddef>
#include <deque>
#include <memory>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class SObject;
}

namespace SasamiEngine::inline Application::Editor
{
    class IEditorObjectLifecycle;

    // Undo / redo of finished editor edits, adds and deletes.
    // An edit entry is the edited object's state before and after one edit (EditorSceneSnapshot::
    // CaptureObject), so undo writes back only that object and leaves whatever the app animates meanwhile
    // alone. Objects are matched by pointer and checked against the app's current lists before use, like
    // the play session; an entry whose object is gone does nothing.
    // Add / delete entries (ED-0) keep an EditorObjectRecipe and go through IEditorObjectLifecycle: undoing
    // a delete creates a new object, so every entry that named the old pointer is remapped to the new one.
    // While an object does not exist its entries name a placeholder that this history keeps allocated,
    // so a later allocation can never reuse that address and be mistaken for it.
    // Material edits are not covered.
    class EditorUndoHistory
    {
    public:
        static constexpr size_t MAX_ENTRIES = 100;

        void SetLifecycle(IEditorObjectLifecycle* lifecycle) { m_lifecycle = lifecycle; }

        // Ignored when `before` and `after` are the same. Clears the redo side.
        void Record(const EditorSceneSnapshot& before, const EditorSceneSnapshot& after);
        // `object` was just created (add) or is about to be destroyed (delete) with this recipe.
        void RecordAdd(const EditorObjectRecipe& recipe, SObject* object);
        void RecordDelete(const EditorObjectRecipe& recipe, SObject* object);
        // False when there is nothing to undo / redo (or an add / delete could not be replayed).
        bool Undo(ApplicationCore& app);
        bool Redo(ApplicationCore& app);
        void Clear();

        size_t UndoCount() const { return m_undo.size(); }
        size_t RedoCount() const { return m_redo.size(); }

    private:
        enum class EntryType { Edit, Add, Delete };
        struct Entry
        {
            EntryType type = EntryType::Edit;
            EditorSceneSnapshot before;
            EditorSceneSnapshot after;
            EditorObjectRecipe recipe;   // Add / Delete
            SObject* object = nullptr;   // Add / Delete: the live object, null while it does not exist
        };
        void Push(Entry entry);
        // Exists = true: make the entry's object exist (undo a delete / redo an add), else remove it.
        bool SetExists(ApplicationCore& app, Entry& entry, bool exists);
        void RemapAll(const void* from, const void* to);
        // Moves every reference to `object` (just destroyed) onto a fresh placeholder; returns it.
        SObject* Tombstone(SObject* object, Entry* extra);

        std::deque<std::unique_ptr<char>> m_tombstones;
        std::deque<Entry> m_undo;
        std::deque<Entry> m_redo;
        IEditorObjectLifecycle* m_lifecycle = nullptr;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
