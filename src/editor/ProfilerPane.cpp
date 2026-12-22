// SPDX-License-Identifier: MS-PL
#include "ProfilerPane.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <CNAUI/scene/canvas/GraphicsContext.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/TableColumn.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/scene/shape/Rectangle.hpp>

#include "Widgets.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::input::MouseButton;
    using scene::input::MouseEvent;
    using scene::layout::BorderPane;
    using scene::layout::HBox;
    using scene::paint::Color;

    namespace
    {
        constexpr double kBar = 3.0;  ///< The width of a frame.
        constexpr double kRow = 22.0;
        struct Part { const char* name; Color color; const char* tip; };
        const std::array<Part, FrameCost::kParts>& parts()
        {
            // Told apart by lightness as well, for those who see colours differently.
            static const std::array<Part, FrameCost::kParts> all{{
                {"Behaviours", Color::rgb(74, 144, 217), "The game's own code"},
                {"Physics", Color::rgb(232, 163, 61), "Bodies and collisions"},
                {"Effects", Color::rgb(176, 118, 214), "Sprite animations and particles"},
                {"Drawing", Color::rgb(64, 160, 120), "Telling the graphics card what to draw; not what the card does with it"},
                {"Other", Color::rgb(138, 146, 158), "Input, sound, loading scenes"}}};
            return all;
        }

        std::string fixed(double value, int digits = 2)
        {
            char text[48];
            std::snprintf(text, sizeof text, "%.*f", digits, value);
            return text;
        }
    }

    ProfilerPane::ProfilerPane(EditorSession& session) : session_(session)
    {
        status_ = std::make_shared<Label>();
        status_->setId("profiler-status");
        grow(status_);
        hold_ = std::make_shared<ToggleButton>("Hold");
        hold_->setId("profiler-hold");
        hold_->setFocusTraversable(false);
        hold_->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
        hold_->setTooltip(std::make_shared<Tooltip>("Keep what is shown while the game runs on"));
        auto bar = styled(std::make_shared<HBox>(6, hold_, status_), "panel-head");
        bar->setAlignment(geometry::Pos::CENTER_LEFT);
        for (const Part& part : parts())
        {
            auto mark = std::make_shared<scene::shape::Rectangle>(10, 10);
            mark->setFill(part.color);
            auto label = std::make_shared<Label>(part.name);
            label->setGraphic(mark);
            label->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
            label->setTooltip(std::make_shared<Tooltip>(part.tip));
            bar->getChildren().add(label);
        }

        canvas_ = std::make_shared<scene::canvas::Canvas>();
        canvas_->setMouseTransparent(true);
        graph_ = std::make_shared<scene::layout::Pane>();
        graph_->setId("profiler-graph");
        graph_->setMinSize(80, 40);
        graph_->setPickOnBounds(true);
        graph_->getChildren().add(canvas_);
        graph_->setOnMouseMoved([this](MouseEvent& event) { pointer_ = event.getX(); });
        graph_->setOnMouseExited([this](MouseEvent&) { pointer_.reset(); });

        table_ = std::make_shared<TableView<BehaviourCost>>();
        table_->setId("profiler-table");
        table_->setFixedCellSize(kRow);
        table_->setPlaceholder(std::make_shared<Label>("What each behaviour takes, while the game runs."));
        const auto column = [this](const char* title, double width, bool numbers, std::function<std::string(const BehaviourCost&)> text) {
            auto made = std::make_shared<TableColumn<BehaviourCost, std::string>>(title);
            made->setCellValueFactory([text = std::move(text)](auto& data) { return text(data.getValue()); });
            made->setPrefWidth(width);
            made->setSortable(false);
            if (numbers) { made->setStyle("-fx-alignment: center-right;"); }
            table_->getColumns().add(made);
        };
        column("Behaviour", 200, false, [](const BehaviourCost& one) { return one.type; });
        column("ms per frame", 120, true, [](const BehaviourCost& one) { return fixed(one.milliseconds, 3); });
        column("Calls", 70, true, [](const BehaviourCost& one) { return fixed(one.calls, 1); });
        table_->setOnMouseClicked([this](MouseEvent& event) {
            if (event.getButton() != MouseButton::PRIMARY || event.getClickCount() != 2 || !onOpen) { return; }
            const int row = table_->getSelectionModel()->getSelectedIndex();
            if (row >= 0 && static_cast<std::size_t>(row) < rows_.size()) { onOpen(rows_[static_cast<std::size_t>(row)].type); }
        });

        auto split = std::make_shared<SplitPane>(graph_, table_);
        split->setDividerPositions(0.66);
        auto panel = styled(std::make_shared<BorderPane>(), "panel");
        panel->setTop(bar);
        panel->setCenter(split);
        panel->setId("profiler");
        node_ = panel;
    }

    std::optional<std::size_t> ProfilerPane::frameAt(double x) const
    {
        const double back = std::floor((graph_->getWidth() - x) / kBar);
        if (back < 0.0 || back >= static_cast<double>(frames_.size())) { return std::nullopt; }
        return frames_.size() - 1 - static_cast<std::size_t>(back);
    }

    std::string ProfilerPane::describe() const
    {
        if (frames_.empty())
        {
            return session_.game().state() == GameWorkflow::State::Playing ? "Waiting for the game's first frames\u2026" : "Play the game to see where its time goes.";
        }
        if (const std::optional<std::size_t> at = pointer_ ? frameAt(*pointer_) : std::nullopt)
        {
            const FrameCost& frame = frames_[*at];
            std::string text = "This frame took " + fixed(frame.whole) + " ms, " + fixed(frame.work()) + " of it work:";
            for (std::size_t i = 0; i < FrameCost::kParts; ++i)
            {
                if (frame.parts[i] >= 0.005f) { text += std::string{" "} + parts()[i].name + " " + fixed(frame.parts[i]); }
            }
            return text;
        }
        double sum = 0.0;
        float longest = 0.0f;
        const std::size_t count = std::min<std::size_t>(frames_.size(), 120);
        for (std::size_t i = frames_.size() - count; i < frames_.size(); ++i) { sum += frames_[i].work(); longest = std::max(longest, frames_[i].work()); }
        std::string text = fixed(rate_, 0) + " frames per second, " + fixed(sum / static_cast<double>(count)) + " ms of work in each, " + fixed(longest) + " at most";
        const JsonValue& stats = session_.game().frameStats();
        const auto number = [&stats](const char* name) { return std::to_string(static_cast<long long>(stats[name].asNumber())); };
        if (stats.contains("entities")) { text += "; " + number("entities") + " entities"; }
        if (stats.contains("drawCalls")) { text += ", " + number("drawCalls") + " draws, " + number("triangles") + " triangles"; }
        return text;
    }

    void ProfilerPane::update()
    {
        const GameProfile& profile = session_.game().profile();
        Seen now{hold_->isSelected() ? seen_.revision : profile.revision(), graph_->getWidth(), graph_->getHeight(), pointer_, light_, hold_->isSelected(),
                 session_.game().state() == GameWorkflow::State::Playing};
        if (now == seen_) { return; }
        if (now.revision != seen_.revision)
        {
            frames_ = profile.frames();
            rate_ = profile.framesPerSecond();
            rows_ = profile.behaviours();
            const int chosen = table_->getSelectionModel()->getSelectedIndex();
            const std::string type = chosen >= 0 && chosen < table_->getItems().size() ? table_->getItems().get(chosen).type : std::string{};
            table_->getItems().setAll(rows_);
            const auto again = std::ranges::find(rows_, type, &BehaviourCost::type);
            if (!type.empty() && again != rows_.end()) { table_->getSelectionModel()->clearAndSelect(static_cast<int>(again - rows_.begin())); }
        }
        seen_ = now;
        status_->setText(describe());
        draw();
    }

    void ProfilerPane::draw()
    {
        const double width = graph_->getWidth(), height = graph_->getHeight();
        canvas_->setWidth(width);
        canvas_->setHeight(height);
        auto& g = canvas_->getGraphicsContext2D();
        const Color ground = light_ ? Color::rgb(251, 251, 252) : Color::rgb(27, 30, 34), line = light_ ? Color::rgb(196, 202, 210) : Color::rgb(70, 77, 87),
                    text = light_ ? Color::rgb(80, 88, 98) : Color::rgb(165, 173, 184);
        g.setFill(ground);
        g.fillRect(0, 0, width, height);
        if (width <= 0 || height <= 0) { return; }

        const std::size_t shown = std::min(frames_.size(), static_cast<std::size_t>(width / kBar) + 1);
        // One frame in fifty may be taller than the room: loading a scene would hide all others.
        std::vector<float> works;
        for (std::size_t i = frames_.size() - shown; i < frames_.size(); ++i) { works.push_back(frames_[i].work()); }
        float highest = 0.0f;
        if (!works.empty())
        {
            const auto usual = works.end() - 1 - static_cast<std::ptrdiff_t>(works.size() / 50);
            std::ranges::nth_element(works, usual);
            highest = *usual;
        }
        // The room is a sixtieth of a second, halved or doubled until the frames fit it well.
        double top = 1000.0 / 60.0 / 8.0;
        while (top < highest * 1.05) { top *= 2.0; }
        const std::optional<std::size_t> pointed = pointer_ ? frameAt(*pointer_) : std::nullopt;
        for (std::size_t back = 0; back < shown; ++back)
        {
            const FrameCost& frame = frames_[frames_.size() - 1 - back];
            const double x = width - static_cast<double>(back + 1) * kBar;
            if (pointed == frames_.size() - 1 - back) { g.setFill(line); g.fillRect(x, 0, kBar, height); }
            double y = height;
            for (std::size_t i = 0; i < FrameCost::kParts; ++i)
            {
                const double tall = std::min(frame.parts[i] / top * height, y);
                g.setFill(parts()[i].color);
                g.fillRect(x, y - tall, kBar - 0.5, tall);
                y -= tall;
            }
        }
        g.setStroke(line);
        g.setLineWidth(1);
        for (const double part : {0.5, 1.0})
        {
            const double y = std::floor(height * (1.0 - part)) + 0.5;
            g.strokeLine(0, y, width, y);
            g.setFill(text);
            g.fillText(fixed(top * part, 1) + " ms", 6, y + 14);
        }
    }
}
