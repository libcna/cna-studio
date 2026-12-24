// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Core/StudioCommand.hpp"

namespace CNA::Studio
{
    bool CommandHistory::execute(std::unique_ptr<StudioCommand> command, MergePolicy policy)
    {
        if (!command) { return false; }

        failure_ = command->tryExecute();
        if (!failure_.empty())
        {
            // What could not be taken back is in the document and in its files. Without an entry
            // nothing could ever undo it, and the document would call itself saved.
            if (command->isPartlyDone()) { record(std::move(command)); mergeChainOpen_ = false; }
            return false;
        }

        // Not into the entry the document was saved at: it would then differ from its file and say it does not.
        if (policy == MergePolicy::MergeWithPrevious && mergeChainOpen_ && cursor_ > 0
            && cursor_ == commands_.size() && savedCursor_ != static_cast<std::ptrdiff_t>(cursor_))
        {
            StudioCommand& previous = *commands_[cursor_ - 1];
            const std::string mergeKey = command->getMergeKey();
            if (!mergeKey.empty() && previous.getMergeKey() == mergeKey && previous.mergeWith(*command))
            {
                // Merged: the previous entry now owns the combined change, so the newer command
                // object is dropped here. Its execute() already ran, which is exactly what the
                // caller wanted -- only the *history entry* was folded away, not the effect.
                return true;
            }
        }

        record(std::move(command));

        // A command that landed opens the chain: whatever follows it *within the same interaction*
        // may fold into it. endInteraction() closes it again.
        mergeChainOpen_ = true;
        return true;
    }

    void CommandHistory::record(std::unique_ptr<StudioCommand> command)
    {
        // Any new entry invalidates the redo tail.
        commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_), commands_.end());
        if (savedCursor_ > static_cast<std::ptrdiff_t>(cursor_))
        {
            // The saved state lived in the tail that was just discarded and is now unreachable:
            // no sequence of undo/redo can return to it, so the document can never again be
            // "not dirty" until it is saved afresh.
            savedCursor_ = -1;
        }

        commands_.push_back(std::move(command));
        cursor_ = commands_.size();
        trimToLimit();
    }

    bool CommandHistory::undo()
    {
        if (!canUndo()) { return false; }
        failure_ = commands_[cursor_ - 1]->tryUndo();
        if (!failure_.empty())
        {
            forgetSavedIfPartly(cursor_);
            return false;
        }
        --cursor_;
        // The next edit is not a part of the gesture that made the entry before.
        mergeChainOpen_ = false;
        return true;
    }

    bool CommandHistory::redo()
    {
        if (!canRedo()) { return false; }
        failure_ = commands_[cursor_]->tryExecute();
        if (!failure_.empty() && !commands_[cursor_]->isPartlyDone()) { return false; }
        ++cursor_;
        mergeChainOpen_ = false;
        if (!failure_.empty())
        {
            forgetSavedIfPartly(cursor_);
            return false;
        }
        return true;
    }

    void CommandHistory::forgetSavedIfPartly(std::size_t cursor)
    {
        // Half of a step is not what was saved, whatever the cursor says.
        if (savedCursor_ == static_cast<std::ptrdiff_t>(cursor) && commands_[cursor - 1]->isPartlyDone()) { savedCursor_ = -1; }
    }

    std::string CommandHistory::getUndoDescription() const
    {
        return canUndo() ? commands_[cursor_ - 1]->getDescription() : std::string{};
    }

    std::string CommandHistory::getRedoDescription() const
    {
        return canRedo() ? commands_[cursor_]->getDescription() : std::string{};
    }

    std::string CommandHistory::getDescriptionAt(std::size_t index) const
    {
        return index < commands_.size() ? commands_[index]->getDescription() : std::string{};
    }

    const StudioCommand* CommandHistory::getCommandAt(std::size_t index) const
    {
        return index < commands_.size() ? commands_[index].get() : nullptr;
    }

    void CommandHistory::clear()
    {
        commands_.clear();
        cursor_ = 0;
        savedCursor_ = 0;
    }

    void CommandHistory::setLimit(std::size_t limit)
    {
        limit_ = limit;
        trimToLimit();
    }

    void CommandHistory::trimToLimit()
    {
        if (limit_ == 0 || commands_.size() <= limit_) { return; }

        const std::size_t excess = commands_.size() - limit_;
        commands_.erase(commands_.begin(), commands_.begin() + static_cast<std::ptrdiff_t>(excess));
        cursor_ = cursor_ >= excess ? cursor_ - excess : 0;
        savedCursor_ = savedCursor_ >= static_cast<std::ptrdiff_t>(excess)
                           ? savedCursor_ - static_cast<std::ptrdiff_t>(excess)
                           : -1;
    }
}
