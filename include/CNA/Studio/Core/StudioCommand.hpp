// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/Core/StudioCommand.hpp
 * @brief The command pattern every document mutation goes through, and the undo/redo stack.
 *
 * Nothing mutates a document directly. Every change -- from the inspector, from a gizmo drag, from
 * a plugin, from the runtime bridge -- is an StudioCommand pushed through CommandHistory. That is
 * a hard rule, decided up front (ANALYSIS.md decision D-06) precisely because retrofitting undo
 * onto direct mutation is the failure mode that kills editors: by the time you notice, every call
 * site is a place undo silently does not work.
 */

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace CNA::Studio
{
    /**
     * @brief One reversible document mutation.
     *
     * A command captures everything it needs to undo itself at construction or at execute() time.
     * It must be re-executable: CommandHistory calls execute() once when pushed and again on every
     * redo, so execute() has to be idempotent with respect to its own undo().
     */
    class StudioCommand
    {
    public:
        virtual ~StudioCommand() = default;

        /** @brief Applies the change. Called once on push and again on each redo. */
        virtual void execute() = 0;

        /**
         * @brief Why the last execute() or undo() changed nothing, once; empty when it did its work.
         *
         * Commands that write files can find no room for them. Such a command leaves everything as it was,
         * and CommandHistory does not count it as done, or as undone.
         */
        [[nodiscard]] std::string takeFailure() { return std::exchange(failure_, {}); }

        /** @brief Reverses the change, restoring exactly the state execute() found. */
        virtual void undo() = 0;

        /** @brief Human-readable label, shown in the undo history panel and the console. */
        [[nodiscard]] virtual std::string getDescription() const = 0;

        /**
         * @brief Identifies what this command targets, for merging.
         *
         * Two commands may only merge when their merge keys are equal. For SetPropertyCommand the
         * key is entity id + component + property name, so dragging one gizmo collapses into a
         * single undo step while alternating between two objects does not.
         *
         * The default empty key means "never merges".
         */
        [[nodiscard]] virtual std::string getMergeKey() const { return {}; }

        /**
         * @brief Folds @p newer into this command, so the pair becomes one undo step.
         *
         * Only called when the merge keys match. The receiver keeps its own *original* undo state
         * and adopts @p newer's *final* state -- that is what makes a thousand mouse-move events
         * during a gizmo drag collapse into one entry that undoes back to where the drag started.
         *
         * @return False when this command declines to merge; the caller then pushes @p newer
         *         as a separate entry.
         */
        virtual bool mergeWith(const StudioCommand& newer) { (void)newer; return false; }

    protected:
        void fail(std::string why) { failure_ = std::move(why); }

    private:
        std::string failure_;
    };

    /**
     * @brief Several commands that undo and redo as one.
     *
     * For actions that are one thing to the user and several to the document: deleting a selection
     * of five entities is one press of Delete, and undoing it should be one press of Ctrl+Z rather
     * than five. Five separate entries would also undo *one at a time*, walking the document back
     * through arrangements it was never in.
     *
     * Undone in reverse order, which is what makes a composite safe to build out of commands that
     * depend on each other's effects.
     */
    class CompositeCommand final : public StudioCommand
    {
    public:
        /**
         * @param description What the history shows for the whole batch.
         * @param mergeKey Non-empty to let consecutive batches fold into one entry, the way a
         *        single continuous command does (`plan.md` STUDIO-14017). A batch is exactly what
         *        a scrub over a multi-selection produces -- one per frame -- and without this each
         *        frame of a forty-pixel drag would be its own undo entry.
         */
        explicit CompositeCommand(std::string description, std::string mergeKey = {})
            : description_(std::move(description)), mergeKey_(std::move(mergeKey))
        {
        }

        /** @brief Adds a command. Ignores null, so a caller can add the result of a failed build. */
        void add(std::unique_ptr<StudioCommand> command)
        {
            if (command) { commands_.push_back(std::move(command)); }
        }

        [[nodiscard]] bool isEmpty() const { return commands_.empty(); }
        [[nodiscard]] std::size_t getCount() const { return commands_.size(); }
        [[nodiscard]] const std::vector<std::unique_ptr<StudioCommand>>& getCommands() const { return commands_; }

        void execute() override
        {
            for (std::size_t done = 0; done < commands_.size(); ++done)
            {
                commands_[done]->execute();
                if (std::string why = commands_[done]->takeFailure(); !why.empty())
                {
                    // All or nothing: a step that did half of its work could not be undone as one.
                    while (done > 0) { commands_[--done]->undo(); }
                    fail(std::move(why));
                    return;
                }
            }
        }

        void undo() override
        {
            // Reverse order: a later command may depend on what an earlier one did, so undoing
            // forwards would ask the earlier one to reverse a state it never produced.
            for (std::size_t left = commands_.size(); left > 0; --left)
            {
                commands_[left - 1]->undo();
                if (std::string why = commands_[left - 1]->takeFailure(); !why.empty())
                {
                    for (std::size_t again = left; again < commands_.size(); ++again) { commands_[again]->execute(); }
                    fail(std::move(why));
                    return;
                }
            }
        }

        [[nodiscard]] std::string getDescription() const override { return description_; }

        [[nodiscard]] std::string getMergeKey() const override { return mergeKey_; }

        /**
         * @brief Folds @p newer into this batch, command by command.
         *
         * All or nothing, and checked before anything is changed: a batch half-merged with the one
         * after it is an undo entry that reverses some of a gesture and not the rest, which is
         * worse than an entry per frame because it looks like it worked.
         */
        bool mergeWith(const StudioCommand& newer) override
        {
            if (mergeKey_.empty()) { return false; }

            const auto* other = dynamic_cast<const CompositeCommand*>(&newer);
            if (other == nullptr || other->mergeKey_ != mergeKey_) { return false; }

            // A batch whose shape changed is a different gesture -- an entity left the selection,
            // or one of them lost the component -- and folding the two would leave the earlier
            // batch's extra commands with nothing to reverse them.
            if (other->commands_.size() != commands_.size()) { return false; }

            for (std::size_t index = 0; index < commands_.size(); ++index)
            {
                const std::string key = commands_[index]->getMergeKey();
                if (key.empty() || key != other->commands_[index]->getMergeKey()) { return false; }
            }

            for (std::size_t index = 0; index < commands_.size(); ++index)
            {
                if (!commands_[index]->mergeWith(*other->commands_[index])) { return false; }
            }
            return true;
        }

    private:
        std::vector<std::unique_ptr<StudioCommand>> commands_;
        std::string description_;
        std::string mergeKey_;
    };

    /** @brief Whether a pushed command may collapse into the previous one. */
    enum class MergePolicy
    {
        /** @brief Always a new undo entry. The default, and correct for discrete edits. */
        NewEntry,

        /**
         * @brief Fold into the previous entry when the merge keys match.
         *
         * Used for continuous input: gizmo drags, slider scrubs, colour-picker motion.
         */
        MergeWithPrevious
    };

    /**
     * @brief The undo/redo stack for one document.
     *
     * Redo is discarded on any new push, which is the behaviour every editor user already expects.
     * The stack is bounded (see setLimit) so that a long session of gizmo dragging cannot grow
     * memory without limit; dropping the oldest entries is safe because they are past the point
     * anyone will realistically undo to.
     */
    class CommandHistory
    {
    public:
        CommandHistory() = default;
        CommandHistory(const CommandHistory&) = delete;
        CommandHistory& operator=(const CommandHistory&) = delete;

        /**
         * @brief Executes @p command and records it.
         *
         * @param command The command; ownership is taken. A null command is ignored.
         * @param policy Whether to attempt a merge with the previous entry.
         * @return False when the command failed. It is not recorded then, and takeFailure() says why.
         */
        bool execute(std::unique_ptr<StudioCommand> command, MergePolicy policy = MergePolicy::NewEntry);

        /**
         * @brief Ends the current interaction, so the next command cannot merge into the last one.
         *
         * The merge key answers "is this the same *edit*" -- entity, component, property. It cannot
         * answer "is this the same *interaction*", because two drags of one slider are identical by
         * every property the key can see and differ only in that the user let go in between. Undoing
         * a change made a minute ago because the same field was touched again is a real way to lose
         * work, so the boundary has to be marked from outside.
         *
         * Cheap and idempotent: the application calls it on every frame where no widget is being
         * dragged, which is the moment a mouse-driven interaction actually ends.
         */
        void endInteraction() { mergeChainOpen_ = false; }

        /** @brief Returns true when there is at least one entry to undo. */
        [[nodiscard]] bool canUndo() const { return cursor_ > 0; }

        /** @brief Returns true when there is at least one undone entry to redo. */
        [[nodiscard]] bool canRedo() const { return cursor_ < commands_.size(); }

        /** @brief Why execute(), undo() or redo() last failed, once. */
        [[nodiscard]] std::string takeFailure() { return std::exchange(failure_, {}); }

        /** @brief Undoes the most recent entry. No-op when canUndo() is false. When it fails it is still done. */
        bool undo();

        /** @brief Redoes the most recently undone entry. No-op when canRedo() is false. */
        bool redo();

        /** @brief Returns the label of the entry undo() would reverse, or an empty string. */
        [[nodiscard]] std::string getUndoDescription() const;

        /** @brief Returns the label of the entry redo() would apply, or an empty string. */
        [[nodiscard]] std::string getRedoDescription() const;

        /**
         * @brief Returns the label of entry @p index, or an empty string when out of range.
         *
         * Indices run oldest first, and an entry keeps its index whether or not it is currently
         * applied -- which is what lets the history panel show the undone tail rather than hiding
         * the very entries a user is trying to get back to.
         */
        [[nodiscard]] std::string getDescriptionAt(std::size_t index) const;

        /**
         * @brief Returns entry @p index, or nullptr when out of range.
         *
         * Needed by anything that has to act on *which* change happened rather than on its label:
         * mirroring an undo into a running player is the case, since an undo is a document change
         * like any other and the player has to see it.
         */
        [[nodiscard]] const StudioCommand* getCommandAt(std::size_t index) const;

        /**
         * @brief Returns the cursor position the document was last saved at, or -1 for none.
         *
         * Negative when the saved state was discarded -- either by a new command overwriting the
         * redo tail it lived in, or by the retention limit dropping it off the front. Both mean the
         * same thing to a reader: no position in this history is the file on disk.
         */
        [[nodiscard]] std::ptrdiff_t getSavedCursor() const { return savedCursor_; }

        /** @brief Drops every entry. Called when a document is closed or reloaded. */
        void clear();

        /** @brief Returns the number of recorded entries, undone ones included. */
        [[nodiscard]] std::size_t getCount() const { return commands_.size(); }

        /** @brief Returns the index of the next entry to redo, i.e. the number of applied entries. */
        [[nodiscard]] std::size_t getCursor() const { return cursor_; }

        /**
         * @brief Marks the current position as the last-saved state.
         *
         * Called by the document save path. isDirty() then reports whether the user has moved away
         * from that position -- in *either* direction, so undoing back past a save also marks the
         * document dirty, which is correct and is a detail editors routinely get wrong.
         */
        void markSaved() { savedCursor_ = static_cast<std::ptrdiff_t>(cursor_); }

        /**
         * @brief Declares that no position in this history is the file on disk.
         *
         * Used after a crash-recovery restore: the document now holds work that was never saved,
         * and a fresh history whose starting point claimed to be "saved" would tell the user the
         * opposite of the truth.
         */
        void markUnsaved() { savedCursor_ = -1; }

        /** @brief Returns true when the document differs from its last-saved state. */
        [[nodiscard]] bool isDirty() const { return static_cast<std::ptrdiff_t>(cursor_) != savedCursor_; }

        /** @brief Sets the maximum number of retained entries. Zero means unbounded. */
        void setLimit(std::size_t limit);

        /** @brief Returns the current retention limit; zero means unbounded. */
        [[nodiscard]] std::size_t getLimit() const { return limit_; }

    private:
        /**
         * @brief Whether a command may still merge into the previous entry.
         *
         * Opened by every command that lands and closed by endInteraction(). Without it, merging is
         * decided by the key alone -- which is right for "the same edit" and wrong for "the same
         * gesture".
         */
        bool mergeChainOpen_ = false;
        std::string failure_;


        void trimToLimit();

        std::vector<std::unique_ptr<StudioCommand>> commands_;
        std::size_t cursor_ = 0;
        std::ptrdiff_t savedCursor_ = 0;
        std::size_t limit_ = 512;
    };
}
