#include "Application/Editor/EditorUndoHistory.h"

#include "Application/Editor/IEditorObjectLifecycle.h"

namespace SasamiEngine::inline Application::Editor
{
    void EditorUndoHistory::Push(Entry entry)
    {
        m_undo.push_back(std::move(entry));
        if (m_undo.size() > MAX_ENTRIES)
        {
            m_undo.pop_front();
        }
        m_redo.clear();
    }

    void EditorUndoHistory::Record(const EditorSceneSnapshot& before, const EditorSceneSnapshot& after)
    {
        if (before.IsEmpty() || after.IsEmpty() || before.SameAs(after))
        {
            return;
        }
        Entry entry;
        entry.before = before;
        entry.after = after;
        Push(std::move(entry));
    }

    void EditorUndoHistory::RecordAdd(const EditorObjectRecipe& recipe, SObject* object)
    {
        Entry entry;
        entry.type = EntryType::Add;
        entry.recipe = recipe;
        entry.object = object;
        Push(std::move(entry));
    }

    void EditorUndoHistory::RecordDelete(const EditorObjectRecipe& recipe, SObject* object)
    {
        Entry entry;
        entry.type = EntryType::Delete;
        entry.recipe = recipe;
        entry.object = object;
        // The object is already destroyed: older entries and this one move to a placeholder.
        Tombstone(object, &entry);
        Push(std::move(entry));
    }

    SObject* EditorUndoHistory::Tombstone(SObject* object, Entry* extra)
    {
        m_tombstones.push_back(std::make_unique<char>());
        SObject* placeholder = reinterpret_cast<SObject*>(m_tombstones.back().get());
        RemapAll(object, placeholder);
        if (extra != nullptr)
        {
            extra->before.RemapObject(object, placeholder);
            extra->after.RemapObject(object, placeholder);
            if (extra->object == object)
            {
                extra->object = placeholder;
            }
            if (extra->recipe.stateObject == object)
            {
                extra->recipe.stateObject = placeholder;
                extra->recipe.state.RemapObject(object, placeholder);
            }
        }
        return placeholder;
    }

    void EditorUndoHistory::RemapAll(const void* from, const void* to)
    {
        for (std::deque<Entry>* side : { &m_undo, &m_redo })
        {
            for (Entry& entry : *side)
            {
                entry.before.RemapObject(from, to);
                entry.after.RemapObject(from, to);
                if (entry.object == from)
                {
                    entry.object = static_cast<SObject*>(const_cast<void*>(to));
                }
                if (entry.recipe.stateObject == from)
                {
                    entry.recipe.stateObject = to;
                    entry.recipe.state.RemapObject(from, to);
                }
            }
        }
    }

    bool EditorUndoHistory::SetExists(ApplicationCore& app, Entry& entry, bool exists)
    {
        if (m_lifecycle == nullptr)
        {
            return false;
        }
        if (!exists)
        {
            if (entry.object == nullptr || !m_lifecycle->Destroy(app, entry.recipe.kind, entry.object))
            {
                return false;
            }
            Tombstone(entry.object, &entry);
            return true;
        }
        SObject* created = m_lifecycle->Instantiate(app, entry.recipe);
        if (created == nullptr)
        {
            return false;
        }
        const SObject* placeholder = entry.object;
        RemapAll(placeholder, created);
        entry.object = created;
        if (entry.recipe.stateObject == placeholder)
        {
            entry.recipe.stateObject = created;
            entry.recipe.state.RemapObject(placeholder, created);
        }
        return true;
    }

    bool EditorUndoHistory::Undo(ApplicationCore& app)
    {
        if (m_undo.empty())
        {
            return false;
        }
        Entry entry = std::move(m_undo.back());
        m_undo.pop_back();
        bool ok = true;
        switch (entry.type)
        {
        case EntryType::Edit: entry.before.Restore(app); break;
        case EntryType::Add: ok = SetExists(app, entry, false); break;
        case EntryType::Delete: ok = SetExists(app, entry, true); break;
        }
        m_redo.push_back(std::move(entry));
        return ok;
    }

    bool EditorUndoHistory::Redo(ApplicationCore& app)
    {
        if (m_redo.empty())
        {
            return false;
        }
        Entry entry = std::move(m_redo.back());
        m_redo.pop_back();
        bool ok = true;
        switch (entry.type)
        {
        case EntryType::Edit: entry.after.Restore(app); break;
        case EntryType::Add: ok = SetExists(app, entry, true); break;
        case EntryType::Delete: ok = SetExists(app, entry, false); break;
        }
        m_undo.push_back(std::move(entry));
        return ok;
    }

    void EditorUndoHistory::Clear()
    {
        m_undo.clear();
        m_redo.clear();
        m_tombstones.clear();
    }
}
