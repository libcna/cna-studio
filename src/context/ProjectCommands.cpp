// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/ProjectCommands.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"

namespace CNA::Studio
{
    namespace
    {
        /** @return Why the project's file was not written, or nothing. One that has no file yet is written later. */
        std::string write(Project& project)
        {
            std::string why;
            if (project.getFilePath().empty() || project.saveToFile({}, &why)) { return {}; }
            return why.empty() ? "the project file cannot be written" : why;
        }
    }

    SetProjectLayersCommand::SetProjectLayersCommand(Project& project,
                                                     ComponentRegistry& registry,
                                                     std::vector<std::string> layers,
                                                     std::optional<Project::LayerPairs> separate)
        : project_(&project),
          registry_(&registry),
          newLayers_(std::move(layers)),
          oldLayers_(project.getLayers()),
          newSeparate_(separate ? std::move(*separate) : project.getSeparateLayers()),
          oldSeparate_(project.getSeparateLayers())
    {
        // An empty list would leave nothing for an entity to be on. An unchanged list would put an
        // entry in the undo history that undoes to the state it is already in, which reads to the
        // user as a broken Ctrl+Z.
        valid_ = !newLayers_.empty() && (newLayers_ != oldLayers_ || newSeparate_ != oldSeparate_);
    }

    void SetProjectLayersCommand::execute()
    {
        if (valid_) { apply(newLayers_, newSeparate_); }
    }

    void SetProjectLayersCommand::undo()
    {
        if (valid_) { apply(oldLayers_, oldSeparate_); }
    }

    void SetProjectLayersCommand::apply(const std::vector<std::string>& layers, const Project::LayerPairs& separate)
    {
        const std::vector<std::string> layersBefore = project_->getLayers();
        const Project::LayerPairs separateBefore = project_->getSeparateLayers();
        project_->setSeparateLayers(separate);
        project_->setLayers(layers);
        applyProjectLayers(*registry_, layers);

        // Written through, like an importer setting. A project change that lived only in memory
        // would be lost by a crash the recovery snapshot cannot help with -- that snapshot holds
        // the scene, not the project. When it cannot be written, everything is as before.
        if (std::string why = write(*project_); !why.empty())
        {
            project_->setSeparateLayers(separateBefore);
            project_->setLayers(layersBefore);
            applyProjectLayers(*registry_, layersBefore);
            fail(why);
        }
    }

    std::string SetProjectLayersCommand::getDescription() const
    {
        if (newLayers_.size() > oldLayers_.size()) { return "Add layer"; }
        if (newLayers_.size() < oldLayers_.size()) { return "Remove layer"; }
        if (newLayers_ == oldLayers_) { return "Choose what collides"; }
        return "Rename layer";
    }

    SetTargetProfilesCommand::SetTargetProfilesCommand(Project& project,
                                                       std::vector<StudioTargetProfile> profiles,
                                                       std::size_t activeIndex,
                                                       std::string description)
        : project_(&project),
          newProfiles_(std::move(profiles)),
          oldProfiles_(project.getTargetProfiles()),
          newActive_(activeIndex),
          oldActive_(project.getActiveTargetProfileIndex()),
          description_(std::move(description))
    {
        // Clamped rather than refused. An index past the end is what "remove the last target"
        // produces on the way, and the caller fixing it up would be the caller doing the same
        // arithmetic in four places.
        if (!newProfiles_.empty() && newActive_ >= newProfiles_.size())
        {
            newActive_ = newProfiles_.size() - 1;
        }

        // An empty list would leave a project that cannot be built and no row to add a target
        // from, which is `SetProjectLayersCommand`'s reasoning about an empty layer list. An
        // unchanged list *and* an unchanged selection would put an entry in the history that
        // undoes to the state it is already in, which reads to the user as a broken Ctrl+Z.
        valid_ = !newProfiles_.empty()
              && (newProfiles_ != oldProfiles_ || newActive_ != oldActive_);
    }

    void SetTargetProfilesCommand::execute()
    {
        if (valid_) { apply(newProfiles_, newActive_); }
    }

    void SetTargetProfilesCommand::undo()
    {
        if (valid_) { apply(oldProfiles_, oldActive_); }
    }

    void SetTargetProfilesCommand::apply(const std::vector<StudioTargetProfile>& profiles,
                                         std::size_t activeIndex)
    {
        const std::vector<StudioTargetProfile> profilesBefore = project_->getTargetProfiles();
        const std::size_t activeBefore = project_->getActiveTargetProfileIndex();

        // The list first, then the index: `setActiveTargetProfileIndex` validates against the list
        // it is given, so an index into the *new* list applied against the old one would be
        // refused whenever the list grew.
        project_->setTargetProfiles(profiles);
        project_->setActiveTargetProfileIndex(activeIndex);

        // Written through, like the two commands above and for the reason they give: the recovery
        // snapshot holds the scene, not the project, so a project change that lived only in memory
        // is a project change a crash loses entirely. When it cannot be written, all is as before.
        if (std::string why = write(*project_); !why.empty())
        {
            project_->setTargetProfiles(profilesBefore);
            project_->setActiveTargetProfileIndex(activeBefore);
            fail(why);
        }
    }

    SetProjectGridSnapCommand::SetProjectGridSnapCommand(Project& project, float step)
        : project_(&project), newStep_(step), oldStep_(project.getGridSnap())
    {
        // An unchanged value would put an entry in the history that undoes to the state it is
        // already in, which reads to the user as a broken Ctrl+Z.
        valid_ = step >= 0.0f && step != oldStep_;
    }

    void SetProjectGridSnapCommand::execute()
    {
        if (valid_) { apply(newStep_); }
    }

    void SetProjectGridSnapCommand::undo()
    {
        if (valid_) { apply(oldStep_); }
    }

    void SetProjectGridSnapCommand::apply(float step)
    {
        const float before = project_->getGridSnap();
        project_->setGridSnap(step);

        // Written through, like the layer list beside it and for the same reason: the recovery
        // snapshot holds the scene, not the project, so a project change that lived only in
        // memory is a project change a crash loses entirely.
        if (std::string why = write(*project_); !why.empty())
        {
            project_->setGridSnap(before);
            fail(why);
        }
    }

    std::string SetProjectGridSnapCommand::getDescription() const
    {
        return newStep_ > 0.0f ? "Set grid snap" : "Use the visible grid for snapping";
    }

    SetStartupSceneCommand::SetStartupSceneCommand(Project& project, std::string scene)
        : project_(&project), new_(std::move(scene)), old_(project.getStartupScene())
    {
    }

    void SetStartupSceneCommand::execute() { apply(new_); }
    void SetStartupSceneCommand::undo() { apply(old_); }

    void SetStartupSceneCommand::apply(const std::string& scene)
    {
        const std::string before = project_->getStartupScene();
        project_->setStartupScene(scene);
        if (std::string why = write(*project_); !why.empty())
        {
            project_->setStartupScene(before);
            fail(why);
        }
    }
}
