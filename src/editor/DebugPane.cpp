// SPDX-License-Identifier: MS-PL
#include "DebugPane.hpp"

#include <algorithm>
#include <filesystem>

#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/HBox.hpp>

#include "Widgets.hpp"

namespace fs = std::filesystem;

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::input::KeyCode;
    using scene::input::KeyEvent;
    using scene::input::MouseEvent;
    using scene::layout::BorderPane;
    using scene::layout::HBox;

    namespace
    {
        constexpr std::chrono::milliseconds kMoment{200};
    }

    DebugPane::DebugPane(EditorSession& session, CodeWorkspace& code) : session_(session), code_(code)
    {
        DebugAdapter& debugger = session_.game().debugger();
        const auto button = [](const char* text, const char* id, const char* tip, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
            made->setTooltip(std::make_shared<Tooltip>(tip));
            made->setFocusTraversable(false);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        resume_ = button("Continue", "debug-continue", "Let the game run on (F5)", [&debugger] { debugger.resume(); });
        pause_ = button("Halt", "debug-halt", "Stop the game where it is now", [&debugger] { debugger.pause(); });
        over_ = button("Step Over", "debug-over", "On to the next line (F10)", [&debugger] { debugger.stepOver(); });
        into_ = button("Step Into", "debug-into", "Into the function that is called (F11)", [&debugger] { debugger.stepInto(); });
        out_ = button("Step Out", "debug-out", "Back to where this function was called (Shift+F11)", [&debugger] { debugger.stepOut(); });
        exceptions_ = std::make_shared<CheckBox>("Stop at exceptions");
        exceptions_->setId("debug-exceptions");
        exceptions_->setTooltip(std::make_shared<Tooltip>("Stop the game wherever a C++ exception is thrown, caught or not"));
        exceptions_->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
        exceptions_->setOnAction([this, &debugger](event::ActionEvent&) { debugger.setStopAtExceptions(exceptions_->isSelected()); });
        status_ = std::make_shared<Label>();
        status_->setId("debug-status");
        grow(status_);
        auto bar = styled(std::make_shared<HBox>(4, resume_, pause_, over_, into_, out_, status_, exceptions_), "panel-head");
        bar->setAlignment(geometry::Pos::CENTER_LEFT);

        calls_ = std::make_shared<ListView<std::string>>();
        calls_->setId("debug-calls");
        calls_->setFixedCellSize(22);
        calls_->setPlaceholder(std::make_shared<Label>("The calls that led to where the game stopped."));
        selection_ = calls_->getSelectionModel()->getSelectedIndices().subscribe([this] {
            if (const int row = calls_->getSelectionModel()->getSelectedIndex(); !syncing_ && row >= 0) { goTo(static_cast<std::size_t>(row)); }
        });
        // The chosen one again, after looking at other code.
        calls_->setOnMouseClicked([this](MouseEvent&) { if (const int row = calls_->getSelectionModel()->getSelectedIndex(); row >= 0 && static_cast<std::size_t>(row) == frame_) { goTo(frame_); } });

        variables_ = std::make_shared<TreeView<DebugRow>>(std::make_shared<TreeItem<DebugRow>>(DebugRow{}));
        variables_->setId("debug-variables");
        variables_->setShowRoot(false);
        variables_->setFixedCellSize(22);
        variables_->getRoot()->setExpanded(true);
        const auto forget = [this] {
            const auto chosen = variables_->getTreeItem(variables_->getSelectionModel()->getSelectedIndex());
            if (chosen == nullptr || !chosen->getValue().watched) { return; }
            std::erase(watched_, chosen->getValue().name);
            variables_->getRoot()->getChildren().remove(chosen);
        };
        variables_->setOnKeyPressed([forget](KeyEvent& event) { if (event.getCode() == KeyCode::DELETE) { forget(); event.consume(); } });
        variables_->setContextMenu(std::make_shared<ContextMenu>(menuItem("Watch No Longer", "debug-unwatch", "", forget)));
        watch_ = std::make_shared<TextField>();
        watch_->setId("debug-watch");
        watch_->setPromptText("Watch an expression, such as speed * elapsed");
        watch_->setOnAction([this](event::ActionEvent&) {
            const std::string text = watch_->getText();
            if (text.empty()) { return; }
            if (std::find(watched_.begin(), watched_.end(), text) == watched_.end()) { watched_.push_back(text); }
            watch_->setText("");
            fillVariables();
        });
        auto right = std::make_shared<BorderPane>();
        right->setCenter(variables_);
        right->setBottom(watch_);
        auto split = std::make_shared<SplitPane>(calls_, right);
        split->setDividerPositions(0.4);
        auto panel = styled(std::make_shared<BorderPane>(), "panel");
        panel->setTop(bar);
        panel->setCenter(split);
        panel->setId("debugger");
        node_ = panel;
    }

    std::string DebugPane::shortPath(const std::string& path) const
    {
        const fs::path inside = session_.studio().hasProject() ? fs::path{path}.lexically_relative(fs::path{session_.studio().getProject().getRootPath()}.lexically_normal()) : fs::path{};
        return inside.empty() || *inside.begin() == ".." ? fs::path{path}.filename().string() : inside.generic_string();
    }

    std::string DebugPane::status() const
    {
        const DebugAdapter& debugger = session_.game().debugger();
        using State = DebugAdapter::State;
        using Reason = DebugAdapter::Reason;
        switch (debugger.state())
        {
            case State::Starting: return "The debugger starts the game\u2026";
            case State::Running: return "The game runs.";
            case State::Halted: break;
            case State::Failed: return debugger.problem();
            default: return "Game > Debug runs the game so that it stops at breakpoints.";
        }
        std::string text;
        switch (debugger.reason())
        {
            case Reason::Breakpoint: text = "Stopped at a breakpoint"; break;
            case Reason::Step: text = "Stopped after a step"; break;
            case Reason::Exception: text = "An exception is thrown"; break;
            case Reason::Signal: text = "The game crashed" + (debugger.detail().empty() ? "" : ": " + debugger.detail()); break;
            default: text = "Stopped"; break;
        }
        if (frame_ < debugger.frames().size() && !debugger.frames()[frame_].path.empty())
        {
            text += ", " + shortPath(debugger.frames()[frame_].path) + ":" + std::to_string(debugger.frames()[frame_].line + 1);
        }
        return text;
    }

    void DebugPane::update()
    {
        DebugAdapter& debugger = session_.game().debugger();
        if (seen_ == debugger.revision()) { return; }
        // A step takes a moment, in which nothing is to flicker.
        if (shown_ != 0 && debugger.state() == DebugAdapter::State::Running)
        {
            const auto now = std::chrono::steady_clock::now();
            if (!since_) { since_ = now; }
            if (now - *since_ < kMoment) { return; }
        }
        since_.reset();
        seen_ = debugger.revision();
        const bool halted = debugger.isHalted();
        for (const auto& one : {resume_, over_, into_, out_}) { one->setDisable(!halted); }
        pause_->setDisable(debugger.state() != DebugAdapter::State::Running);

        const std::vector<DebugFrame>& frames = debugger.frames();
        if (!halted || frames.empty())
        {
            if (std::exchange(shown_, 0) != 0)
            {
                syncing_ = true;
                calls_->getItems().clear();
                syncing_ = false;
                fillVariables();
                code_.setHaltedAt({}, 0);
            }
            frame_ = 0;
            status_->setText(status());
            return;
        }
        if (std::exchange(shown_, debugger.halt()) == debugger.halt()) { return; }
        std::vector<std::string> calls;
        for (const DebugFrame& frame : frames) { calls.push_back(frame.function + (frame.path.empty() ? "" : "   " + shortPath(frame.path) + ":" + std::to_string(frame.line + 1))); }
        // After a crash or an exception inside a library, the call of the user's own code tells more.
        std::size_t first = 0;
        const fs::path project = session_.studio().hasProject() ? fs::path{session_.studio().getProject().getRootPath()}.lexically_normal() : fs::path{};
        if (debugger.reason() != DebugAdapter::Reason::Step && debugger.reason() != DebugAdapter::Reason::Breakpoint)
        {
            const auto own = std::find_if(frames.begin(), frames.end(), [&](const DebugFrame& frame) {
                const fs::path inside = fs::path{frame.path}.lexically_relative(project);
                return !frame.path.empty() && !inside.empty() && *inside.begin() != "..";
            });
            if (own != frames.end()) { first = static_cast<std::size_t>(own - frames.begin()); }
        }
        syncing_ = true;
        calls_->getItems().setAll(calls);
        calls_->getSelectionModel()->clearAndSelect(static_cast<int>(first));
        calls_->scrollTo(static_cast<int>(first));
        syncing_ = false;
        if (onHalted) { onHalted(); }
        goTo(first);
    }

    void DebugPane::goTo(std::size_t frame)
    {
        const std::vector<DebugFrame>& frames = session_.game().debugger().frames();
        if (frame >= frames.size()) { return; }
        frame_ = frame;
        status_->setText(status());
        const DebugFrame& chosen = frames[frame];
        std::error_code code;
        const bool there = !chosen.path.empty() && fs::is_regular_file(chosen.path, code);
        code_.setHaltedAt(there ? chosen.path : std::string{}, chosen.line, chosen.id);
        if (there && onShow) { onShow(chosen.path, {chosen.line, 0}); }
        fillVariables();
    }

    DebugPane::Item DebugPane::itemOf(const DebugVariable& variable, const std::string& path, bool watched)
    {
        const std::string own = path + "/" + variable.name;
        auto item = std::make_shared<TreeItem<DebugRow>>(DebugRow{own, variable.name, variable.value, variable.type, variable.parts, watched});
        if (variable.parts == 0) { return item; }
        // Something to open, until it is known what is in it.
        item->getChildren().add(std::make_shared<TreeItem<DebugRow>>(DebugRow{own + "/", {}, "\u2026", {}, 0, false}));
        (void)item->expandedProperty().subscribe([this, raw = item.get()] {
            if (raw->isExpanded()) { opened_.insert(raw->getValue().path); open(raw->shared_from_this()); }
            else { opened_.erase(raw->getValue().path); }
        });
        return item;
    }

    void DebugPane::open(const Item& item)
    {
        const auto& children = item->getChildren();
        if (children.size() != 1 || !children.get(0)->getValue().path.ends_with("/")) { return; }  // They are there.
        session_.game().debugger().variables(item->getValue().parts, [this, weak = std::weak_ptr{item}](const std::vector<DebugVariable>& found) {
            if (const Item parent = weak.lock()) { fill(parent, found, parent->getValue().path); }
        });
    }

    void DebugPane::fill(const Item& parent, const std::vector<DebugVariable>& variables, const std::string& path)
    {
        std::vector<Item> items;
        for (const DebugVariable& variable : variables) { items.push_back(itemOf(variable, path)); }
        parent->getChildren().setAll(items);
        for (const Item& item : items) { if (opened_.contains(item->getValue().path)) { item->setExpanded(true); } }
    }

    void DebugPane::fillVariables()
    {
        DebugAdapter& debugger = session_.game().debugger();
        if (!debugger.isHalted() || frame_ >= debugger.frames().size())
        {
            // Watched when the game stops next.
            std::vector<Item> waiting;
            for (const std::string& text : watched_) { waiting.push_back(itemOf({text, "not known while the game runs", {}, 0}, "?", true)); }
            variables_->getRoot()->getChildren().setAll(waiting);
            return;
        }
        const std::int64_t frame = debugger.frames()[frame_].id;
        // All of them at once, so that the list does not flicker with every step.
        struct Gathered { std::vector<DebugVariable> watched, locals; std::size_t missing = 1; };
        auto gathered = std::make_shared<Gathered>();
        gathered->watched.resize(watched_.size());
        gathered->missing += watched_.size();
        const auto done = [this, gathered, at = frame_] {
            if (--gathered->missing > 0 || at != frame_) { return; }
            std::vector<Item> items;
            for (const DebugVariable& one : gathered->watched) { items.push_back(itemOf(one, "?", true)); }
            for (const DebugVariable& one : gathered->locals) { items.push_back(itemOf(one, "")); }
            variables_->getRoot()->getChildren().setAll(items);
            for (const Item& item : items) { if (opened_.contains(item->getValue().path)) { item->setExpanded(true); } }
        };
        for (std::size_t i = 0; i < watched_.size(); ++i)
        {
            debugger.evaluate(watched_[i], frame, false, [gathered, i, done](bool, const DebugVariable& value) { gathered->watched[i] = value; done(); });
        }
        debugger.locals(frame, [gathered, done](const std::vector<DebugVariable>& found) { gathered->locals = found; done(); });
    }
}
