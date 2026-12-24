// SPDX-License-Identifier: MS-PL
/**
 * @file StudioRecovery.cpp
 * @brief When a snapshot is written, when it is dropped, and what to do with one that was found.
 *
 * Moved here from `StudioApplication` unchanged in behaviour, so both Studio UIs run one flow
 * rather than two that agree today.
 */

#include "CNA/Studio/StudioRecovery.hpp"

#include "CNA/Studio/StudioContext.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>

namespace CNA::Studio
{
    StudioRecoverySession::StudioRecoverySession(StudioContext& context) : context_(context) {}

    void StudioRecoverySession::setDirectory(const std::string& directory)
    {
        if (directory.empty()) { return; }
        store_ = RecoveryStore{directory};
    }

    void StudioRecoverySession::reset()
    {
        recoverable_.reset();
        suspensionReported_ = false;
    }

    bool StudioRecoverySession::scan()
    {
        reset();

        // Not conditioned on the interval, deliberately -- and this is a change from what the Dear
        // ImGui host did. Turning autosave off stops new snapshots being *written*; it cannot mean
        // that one already on disk becomes unreachable. A user who turns autosave off after a crash
        // would otherwise have lost the work permanently, with the file sitting there.
        //
        // **And not conditioned on there being a project** (`plan.md` STUDIO-31001). It was, and
        // that made the snapshots written for a project-less scene unreachable forever: `update()`
        // has no such condition, so it wrote one every interval, and nothing could ever offer it
        // back. Creating an entity is deliberately enabled with no project open -- "a user trying
        // out the editor before creating a project can still build a scene, and refusing them
        // would be refusing the first thing they try" -- so the one user with nothing saved
        // anywhere, who has the most to lose, was the one user autosave silently could not help.
        //
        // A project-less scene's snapshot is filed under an empty project path, which is exactly
        // what `getFilePath()` returns when no project is open, so it is found the same way
        // everything else is.
        for (RecoverySnapshot& snapshot : store_.list())
        {
            if (snapshot.projectPath != context_.getProject().getFilePath()) { continue; }
            const bool isOpen = snapshot.sceneId == context_.getScene().getSceneId();
            if (!recoverable_ || isOpen) { recoverable_ = std::move(snapshot); }
            if (isOpen) { break; }
        }
        if (!recoverable_) { return false; }

        // A warning, not information: the alternative reading of this state is that the user's
        // last session ended without saving, and either way there is work on disk that the
        // document in front of them does not contain.
        context_.log(LogSeverity::Warning,
                     "Unsaved changes to scene '" + recoverable_->sceneName + "' from "
                         + formatRecoveryTime(recoverable_->savedAtSeconds)
                         + " were found. File > Recover Unsaved Scene restores them; "
                           "File > Discard Recovered Scene throws them away.");
        return true;
    }

    std::string StudioRecoverySession::describe() const
    {
        if (!recoverable_) { return {}; }
        const auto now = static_cast<std::int64_t>(std::time(nullptr));
        std::string text = "Studio ended before '" + recoverable_->sceneName + "' was saved. A copy from " + formatRecoveryTime(recoverable_->savedAtSeconds) + ", "
                         + formatRecoveryAge(now - recoverable_->savedAtSeconds) + ", can be shown again. ";
        if (recoverable_->scenePath.empty()) { return text + "It was never saved to a file."; }
        std::error_code gone;
        const std::filesystem::path path{recoverable_->scenePath};
        const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(path, gone);
        const std::string name = path.lexically_relative(context_.getProject().getRootPath()).generic_string();
        if (gone) { return text + "Its file, " + name + ", is no longer there; saving writes it anew."; }
        const std::int64_t written = now - std::chrono::duration_cast<std::chrono::seconds>(age).count();
        text += "Its file, " + name + ", was written " + (written > recoverable_->savedAtSeconds ? "later, on " : "before that, on ") + formatRecoveryTime(written);
        return text + (written > recoverable_->savedAtSeconds ? ", and may hold newer work. " : ". ") + "It does not change until you save.";
    }

    bool StudioRecoverySession::recover()
    {
        if (!recoverable_) { return false; }

        const RecoverySnapshot snapshot = *recoverable_;

        const SceneLoadResult result =
            context_.getScene().loadFromJson(snapshot.scene, context_.getComponentRegistry());
        if (!result.succeeded)
        {
            // The snapshot stays. A recovery that failed is not a reason to delete the only copy
            // of the work it was holding.
            context_.log(LogSeverity::Error, "Cannot recover the scene: " + result.errorMessage);
            return false;
        }

        for (const std::string& warning : result.warnings)
        {
            context_.log(LogSeverity::Warning, "Recovered scene: " + warning);
        }

        // Of the file it came from. The one that is open now may be another, and saving would
        // write this scene over it.
        context_.setScenePath(snapshot.scenePath);
        context_.clearSelection();
        context_.getHistory().clear();

        // The recovered document was never saved, so no position in the fresh history is the file
        // on disk. Saying otherwise would let the user close the editor believing it was.
        context_.getHistory().markUnsaved();

        reset();

        context_.log(LogSeverity::Info,
                     "Recovered scene '" + context_.getScene().getName() + "' from "
                         + formatRecoveryTime(snapshot.savedAtSeconds)
                         + ". The file on disk is unchanged until you save. Undo history was not "
                           "recovered.");
        return true;
    }

    bool StudioRecoverySession::discard()
    {
        if (!recoverable_) { return false; }

        const std::string name = recoverable_->sceneName;
        store_.discard(recoverable_->sceneId);

        context_.log(LogSeverity::Info, "Discarded the recovered copy of '" + name + "'.");
        (void)scan();
        return true;
    }

    void StudioRecoverySession::discardForCurrentScene()
    {
        const Uuid scene = context_.getScene().getSceneId();
        if (recoverable_ && recoverable_->sceneId == scene) { return; }
        store_.discard(scene);
        written_ = {};
    }

    void StudioRecoverySession::update(double deltaSeconds)
    {
        if (intervalSeconds_ <= 0.0) { return; }

        const SceneDocument& scene = context_.getScene();

        if (!context_.getHistory().isDirty())
        {
            // The document matches its file, so there is nothing a snapshot could rescue. Dropping
            // it here is what stops the next start-up offering a recovery of work already saved --
            // an offer that trains users to click "discard" without reading it.
            if (written_.isValid())
            {
                store_.discard(written_);
                written_ = {};
            }
            elapsedSeconds_ = 0.0;
            return;
        }

        elapsedSeconds_ += deltaSeconds;
        if (elapsedSeconds_ < intervalSeconds_) { return; }
        elapsedSeconds_ = 0.0;

        // Never write over work from a previous session that the user has not answered for yet.
        // The current session's unsaved seconds are worth less than the previous session's unsaved
        // hours, and the snapshot file is keyed by scene id, so this would overwrite it.
        if (recoverable_ && recoverable_->sceneId == scene.getSceneId())
        {
            if (!suspensionReported_)
            {
                suspensionReported_ = true;
                context_.log(LogSeverity::Warning,
                             "Autosave is suspended while recovered work from a previous session is "
                             "waiting. Recover it or discard it from the File menu.");
            }
            return;
        }

        RecoverySnapshot snapshot;
        snapshot.projectPath = context_.getProject().getFilePath();
        snapshot.scenePath = context_.getScenePath();
        snapshot.sceneName = scene.getName();
        snapshot.sceneId = scene.getSceneId();
        snapshot.savedAtSeconds = static_cast<std::int64_t>(std::time(nullptr));
        snapshot.scene = scene.toJson();

        std::string errorMessage;
        if (!store_.write(snapshot, &errorMessage))
        {
            // Said once. An editor that repeats a filesystem complaint every thirty seconds is one
            // whose console nobody reads.
            if (!failureReported_)
            {
                failureReported_ = true;
                context_.log(LogSeverity::Error,
                             "Cannot write a crash-recovery snapshot: " + errorMessage);
            }
            return;
        }

        written_ = scene.getSceneId();
        failureReported_ = false;
    }
}
