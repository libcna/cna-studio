// SPDX-License-Identifier: MS-PL
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <CNAUI/scene/control/ScrollPane.hpp>
#include <CNAUI/scene/layout/VBox.hpp>

#include "CNA/Studio/Editor/EditorSession.hpp"

namespace CNA::Studio::Editor
{
    /**
     * @brief The selected entity's components, drawn from their descriptors.
     *
     * Knows no component by name: a behaviour written a minute ago is edited like a built-in one.
     * Nodes are made only when the entity or its set of components changes. Otherwise the values are
     * shown anew in the nodes there are, so that a field keeps the keyboard while something moves.
     *
     * Every node has an identifier, `component/property` or `component/property/x`, by which tests
     * and style sheets find it.
     */
    class Inspector
    {
    public:
        explicit Inspector(EditorSession& session);

        [[nodiscard]] const std::shared_ptr<cnaui::scene::control::ScrollPane>& node() const { return scroll_; }
        /** @brief Shows what changed. Once per frame, outside event handlers. */
        void refresh();
        /** @brief Asks for a name and creates a behaviour; the window has the dialog. */
        std::function<void()> onNewBehaviour;
        /** @brief Shows the source file of a behaviour, given as the project names it. */
        std::function<void(const std::string& path)> onOpenSource;
        /** @brief The file a behaviour is written in, as the project names it; empty for other components. */
        [[nodiscard]] std::string sourceOf(const std::string& typeId) const;
        /** @brief The tile that is painted with, and what to do when another is chosen from the sheet. */
        std::function<std::int64_t()> brush;
        /** @brief Plays a sound so that it is heard here. */
        std::function<void(const Uuid& clip, float volume, float pitch, float pan)> onListen;
        std::function<void()> onStopListening;
        std::function<void(std::int64_t tile)> onTile;

    private:
        /** @param interaction More changes of the same gesture follow. */
        using Commit = std::function<void(PropertyValue value, bool interaction)>;
        struct ValueEditor
        {
            std::shared_ptr<cnaui::scene::Node> node;
            std::function<void(const PropertyValue&)> show;
        };

        [[nodiscard]] std::string signature() const;
        /** @brief Of what is shown when no entity is selected. */
        [[nodiscard]] std::string assetSignature() const;
        void rebuild();
        void buildEntity(const StudioEntity& entity);
        void buildComponent(const StudioEntity& entity, const StudioComponent& component);
        void buildPrefab(const StudioEntity& entity);
        /** @brief The sheet of a tilemap, to choose a tile from. */
        void buildPalette(const Uuid& entity, cnaui::scene::layout::VBox& body);
        void buildScene();
        void buildAsset(const AssetRecord& asset);
        void buildMaterial(const AssetRecord& asset);
        void buildEnvironmentMap(const AssetRecord& asset);
        void buildImportSettings(const AssetRecord& asset);
        /** @brief What the file is, what uses it and what it uses. */
        void buildFacts(const AssetRecord& asset);
        /** @brief What could stand for an asset whose file is gone. */
        void buildRelink(const AssetRecord& asset);
        /** @param how Says what to play when the button is pressed. */
        void buildListen(cnaui::scene::layout::VBox& body, std::function<void()> how);
        [[nodiscard]] std::shared_ptr<cnaui::scene::layout::VBox> addSection(const std::string& title);
        void addHint(cnaui::scene::layout::VBox& body, const std::string& text, bool problem = false);
        /**
         * @brief A row with the property's name, its editor and a button that takes a change back.
         * @param reset What that button does, instead of setting the default.
         * @param differs When it is there, instead of whenever the value is not the default.
         * @param mixed Whether the selected entities have different values; the one shown is the first one's.
         */
        void addProperty(cnaui::scene::layout::VBox& body, const PropertyDescriptor& property, const std::string& nodeId, const Commit& commit,
                         std::function<std::optional<PropertyValue>()> read, const std::string& resetTip = "Back to the default", std::function<void()> reset = {},
                         std::function<bool()> differs = {}, std::function<bool()> mixed = {});
        void buildAddButton();
        [[nodiscard]] ValueEditor makeEditor(const PropertyDescriptor& property, const std::string& id, Commit commit);
        [[nodiscard]] ValueEditor makeNumbers(const std::vector<std::string>& names, const PropertyDescriptor& property, const std::string& id, bool whole,
                                              std::function<std::vector<double>(const PropertyValue&)> split,
                                              std::function<PropertyValue(const PropertyValue&, std::size_t, double)> join, Commit commit);
        [[nodiscard]] ValueEditor makeChoice(const std::string& id, std::vector<std::pair<std::string, PropertyValue>> options, Commit commit);
        [[nodiscard]] ValueEditor makeList(const PropertyDescriptor& property, const std::string& id, Commit commit);

        EditorSession& session_;
        std::shared_ptr<cnaui::scene::layout::VBox> content_;
        std::shared_ptr<cnaui::scene::control::ScrollPane> scroll_;
        std::vector<std::function<void()>> rows_;  ///< Each shows its value as it is now.
        std::string built_;
        std::uint64_t seen_ = 0;
        std::function<void()> showBrush_;  ///< Marks the brush in the sheet; empty without one.
        std::shared_ptr<bool> showing_ = std::make_shared<bool>(false);  ///< Nodes are being told values; they must not commit them.
    };
}
