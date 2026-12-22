// SPDX-License-Identifier: MS-PL
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <CNAUI/scene/canvas/Canvas.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/TableView.hpp>
#include <CNAUI/scene/control/ToggleButton.hpp>
#include <CNAUI/scene/layout/Pane.hpp>

#include "CNA/Studio/Editor/EditorSession.hpp"
#include "CNA/Studio/GameProfile.hpp"

namespace CNA::Studio::Editor
{
    /** @brief Where the running game's time goes: a bar for each frame, and what each behaviour takes. */
    class ProfilerPane
    {
    public:
        explicit ProfilerPane(EditorSession& session);

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Node>& node() const { return node_; }
        /** @brief Once per frame while it is shown. */
        void update();
        void setLight(bool light) { light_ = light; }
        /** @brief A double click on a behaviour. */
        std::function<void(const std::string& typeId)> onOpen;

        [[nodiscard]] const std::vector<BehaviourCost>& rows() const { return rows_; }
        [[nodiscard]] std::string status() const { return status_->getText(); }

    private:
        void draw();
        [[nodiscard]] std::string describe() const;
        /** @brief The frame at @p x of the graph. */
        [[nodiscard]] std::optional<std::size_t> frameAt(double x) const;

        EditorSession& session_;
        std::shared_ptr<cnaui::scene::Node> node_;
        std::shared_ptr<cnaui::scene::control::Label> status_;
        std::shared_ptr<cnaui::scene::control::ToggleButton> hold_;
        std::shared_ptr<cnaui::scene::layout::Pane> graph_;
        std::shared_ptr<cnaui::scene::canvas::Canvas> canvas_;
        std::shared_ptr<cnaui::scene::control::TableView<BehaviourCost>> table_;
        std::deque<FrameCost> frames_;
        std::vector<BehaviourCost> rows_;
        double rate_ = 0.0;
        std::optional<double> pointer_;
        bool light_ = false;
        struct Seen
        {
            std::uint64_t revision = ~0ull;
            double width = 0, height = 0;
            std::optional<double> pointer;
            bool light = false, held = false, playing = false;
            friend bool operator==(const Seen&, const Seen&) = default;
        } seen_;
    };
}
