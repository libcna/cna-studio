// SPDX-License-Identifier: MS-PL
#include "CodePane.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>

#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/ToggleButton.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/VBox.hpp>

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::NodePtr;
    using scene::input::KeyCode;
    using scene::input::KeyEvent;
    using scene::input::MouseEvent;
    using scene::layout::BorderPane;
    using scene::layout::HBox;
    using scene::layout::Priority;
    using scene::layout::VBox;

    namespace
    {
        std::shared_ptr<TextField> field(const char* id, const char* prompt, int columns)
        {
            auto made = std::make_shared<TextField>();
            made->setId(id);
            made->setPromptText(prompt);
            made->setPrefColumnCount(columns);
            return made;
        }

        std::shared_ptr<Button> button(const char* text, const char* id, const char* tip, std::function<void()> action)
        {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setTooltip(std::make_shared<Tooltip>(tip));
            made->setFocusTraversable(false);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        }

        std::string lowered(std::string text)
        {
            for (char& c : text) { if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c - 'A' + 'a'); } }
            return text;
        }
    }

    CodePane::CodePane(CodeWorkspace& code) : code_(code), view_(std::make_shared<CodeView>(code))
    {
        view_->onFind = [this] { find(); };
        view_->onGoToLine = [this] { goToLine(); };
        view_->onSave = [this] { if (onSave) { onSave(); } };
        tabs_ = std::make_shared<HBox>(2);
        tabs_->setId("code-tabs");
        tabs_->getStyleClass().add("code-tabs");
        place_ = std::make_shared<Label>();
        place_->setId("code-place");
        place_->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
        message_ = std::make_shared<Label>();
        message_->setId("code-message");
        message_->setMaxWidth(1e6);
        HBox::setHgrow(message_, Priority::ALWAYS);
        auto foot = std::make_shared<HBox>(12, message_, place_);
        foot->getStyleClass().add("code-foot");
        auto middle = std::make_shared<BorderPane>();
        middle->setTop(tabs_);
        middle->setCenter(view_);
        middle->setBottom(std::make_shared<VBox>(0, buildFindBar(), foot));
        auto split = std::make_shared<SplitPane>(buildFiles(), middle);
        split->setDividerPositions(0.2);
        SplitPane::setResizableWithParent(*split->getItems().get(0), false);
        node_ = split;
    }

    NodePtr CodePane::buildFiles()
    {
        filter_ = field("code-filter", "Go to file", 12);
        everywhere_ = field("code-search", "Search in project", 12);
        list_ = std::make_shared<ListView<std::string>>();
        list_->setId("code-files");
        list_->setFixedCellSize(22);
        list_->setPlaceholder(std::make_shared<Label>("No files."));
        const auto changed = [this] { listShown_.clear(); nextLook_ = {}; };
        subscriptions_.emplace_back(filter_->textProperty().subscribe(changed));
        subscriptions_.emplace_back(everywhere_->textProperty().subscribe(changed));
        const auto go = [this](int row) {
            if (row < 0 || static_cast<std::size_t>(row) >= rows_.size()) { return; }
            const Row chosen = rows_[static_cast<std::size_t>(row)];
            if (open(chosen.file, chosen.range ? std::optional{chosen.range->start} : std::nullopt) && chosen.range)
            {
                code_.active()->cursor.select(*chosen.range);
            }
        };
        list_->setOnMouseClicked([this, go](MouseEvent&) { go(list_->getSelectionModel()->getSelectedIndex()); });
        list_->setOnKeyPressed([this, go](KeyEvent& event) {
            if (event.getCode() == KeyCode::ENTER) { go(list_->getSelectionModel()->getSelectedIndex()); event.consume(); }
        });
        for (const auto& one : {filter_, everywhere_})
        {
            one->setOnAction([this, go](event::ActionEvent&) { refreshList(); go(0); });
            one->setOnKeyPressed([this](KeyEvent& event) {
                if (event.getCode() == KeyCode::DOWN) { list_->requestFocus(); list_->getSelectionModel()->clearAndSelect(0); event.consume(); }
                else if (event.getCode() == KeyCode::ESCAPE) { filter_->setText(""); everywhere_->setText(""); view_->requestFocus(); event.consume(); }
            });
        }
        auto fields = std::make_shared<VBox>(4, filter_, everywhere_);
        fields->getStyleClass().add("panel-head");
        auto panel = std::make_shared<BorderPane>();
        panel->setTop(fields);
        panel->setCenter(list_);
        panel->getStyleClass().add("panel");
        panel->setMinWidth(120);
        return panel;
    }

    NodePtr CodePane::buildFindBar()
    {
        find_ = field("code-find", "Find", 18);
        replace_ = field("code-replace", "Replace with", 18);
        matchCase_ = std::make_shared<CheckBox>("Match case");
        matchCase_->setId("code-match-case");
        found_ = std::make_shared<Label>();
        found_->setId("code-found");
        found_->getStyleClass().add("hint");
        const auto changed = [this] { view_->mark(search()); statusShown_.clear(); };
        subscriptions_.emplace_back(find_->textProperty().subscribe(changed));
        subscriptions_.emplace_back(matchCase_->selectedProperty().subscribe(changed));
        find_->setOnKeyPressed([this](KeyEvent& event) {
            if (event.getCode() == KeyCode::ENTER) { findNext(event.isShiftDown()); event.consume(); }
        });
        findBar_ = std::make_shared<HBox>(6, find_, button("\u2191", "find-previous", "The one before (Shift+Enter)", [this] { findNext(true); }),
                                          button("\u2193", "find-next", "The next one (Enter)", [this] { findNext(false); }), matchCase_, found_, replace_,
                                          button("Replace", "replace-one", "Replace this one and go to the next", [this] { replaceOne(); }),
                                          button("Replace All", "replace-all", "Replace all in this file", [this] { replaceAll(); }),
                                          button("\u00d7", "find-close", "Close (Escape)", [this] { closeFind(); }));
        findBar_->setAlignment(geometry::Pos::CENTER_LEFT);
        findBar_->getStyleClass().add("code-foot");
        findBar_->setVisible(false);
        findBar_->setManaged(false);
        findBar_->addEventHandler(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            if (event.getCode() == KeyCode::ESCAPE) { closeFind(); event.consume(); }
        });
        return findBar_;
    }

    // --- showing ----------------------------------------------------------------------------------

    void CodePane::update()
    {
        const bool other = view_->file() != code_.active();
        view_->show(code_.active());
        if (other && code_.active() != nullptr) { view_->reveal(true); }
        if (seen_ != code_.revision() || other)
        {
            seen_ = code_.revision();
            // A jump may have moved the caret within the file that was shown already.
            if (!other) { view_->reveal(true); }
        }
        refreshTabs();
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextLook_)
        {
            nextLook_ = now + std::chrono::seconds{1};
            files_ = code_.projectFiles();
            refreshList();
        }
        refreshStatus();
        view_->update();
    }

    void CodePane::refreshTabs()
    {
        std::string shown;
        for (const auto& file : code_.files()) { shown += file->path + (file->text.isModified() ? "*" : "") + (file->changedOutside ? "!" : "") + (file.get() == code_.active() ? "<" : "") + "\n"; }
        if (shown == tabsShown_) { return; }
        tabsShown_ = shown;
        std::vector<NodePtr> tabs;
        for (const auto& one : code_.files())
        {
            CodeFile* file = one.get();
            auto name = std::make_shared<ToggleButton>(std::filesystem::path{file->path}.filename().string() + (file->text.isModified() ? " \u2022" : ""));
            name->setId("tab/" + file->name);
            name->setSelected(file == code_.active());
            name->setFocusTraversable(false);
            name->setTooltip(std::make_shared<Tooltip>(file->path + (file->readOnly ? " (read only)" : "")));
            name->getStyleClass().add("code-tab");
            // The tabs are made anew in the next frame, not inside their own handlers.
            name->setOnAction([this, file](event::ActionEvent&) { code_.activate(file); tabsShown_.clear(); view_->requestFocus(); });
            auto close = button("\u00d7", ("close/" + file->name).c_str(), "Close (unsaved changes are asked about)", [this, file] {
                if (file->text.isModified() && onCloseModified) { onCloseModified(*file); } else { code_.close(file); }
            });
            close->getStyleClass().add("flat");
            auto tab = std::make_shared<HBox>(0, name, close);
            tab->setAlignment(geometry::Pos::CENTER_LEFT);
            tabs.push_back(tab);
        }
        tabs_->getChildren().setAll(std::move(tabs));
    }

    void CodePane::refreshList()
    {
        std::vector<Row> rows;
        std::vector<std::string> texts;
        const std::string wanted = everywhere_->getText(), filter = lowered(filter_->getText());
        if (!wanted.empty())
        {
            for (const CodeMatch& match : code_.findInFiles({.text = wanted}, 500))
            {
                if (!filter.empty() && lowered(match.file).find(filter) == std::string::npos) { continue; }
                const std::size_t begin = std::min(match.line.find_first_not_of(" \t"), match.line.size());
                rows.push_back({match.file, match.range});
                texts.push_back(match.file + ":" + std::to_string(match.range.start.line + 1) + "  " + match.line.substr(begin, 200));
            }
        }
        else
        {
            for (const std::string& file : files_)
            {
                if (filter.empty() || lowered(file).find(filter) != std::string::npos) { rows.push_back({file, {}}); texts.push_back(file); }
            }
        }
        std::string shown;
        for (const std::string& text : texts) { shown += text + "\n"; }
        rows_ = std::move(rows);
        if (shown == listShown_ && list_->getItems().size() == static_cast<int>(texts.size())) { return; }
        listShown_ = shown;
        list_->getItems().setAll(std::move(texts));
    }

    void CodePane::refreshStatus()
    {
        const CodeFile* file = code_.active();
        std::string place, message, found;
        bool problem = false;
        if (file != nullptr)
        {
            const TextPosition caret = file->cursor.caret();
            place = "Line " + std::to_string(caret.line + 1) + ", column " + std::to_string(file->text.visualColumn(caret, CodeCursor::kTabWidth) + 1);
            if (file->readOnly) { place = "Read only   " + place; }
            message = code_.help();
            if (file->changedOutside) { message = "Another program has changed this file. Saving replaces what it wrote."; problem = true; }
            for (const CodeDiagnostic& one : file->problems)
            {
                if (one.severity <= 2 && one.range.start.line <= caret.line && caret.line <= one.range.end.line) { message = one.message.substr(0, one.message.find('\n')); problem = true; break; }
            }
        }
        const std::string all = place + "\n" + message + "\n" + (file != nullptr ? file->path + std::to_string(file->text.revision()) : std::string{});
        if (all == statusShown_) { return; }
        statusShown_ = all;
        place_->setText(place);
        message_->setText(message);
        message_->pseudoClassStateChanged(css::PseudoClass::getPseudoClass("problem"), problem);
        if (findBar_->isVisible() && file != nullptr && !find_->getText().empty())
        {
            const std::vector<TextRange> matches = file->text.findAll(search());
            const auto at = std::find(matches.begin(), matches.end(), file->cursor.selection());
            found = matches.empty() ? "None" : at != matches.end() ? std::to_string(at - matches.begin() + 1) + " of " + std::to_string(matches.size()) : std::to_string(matches.size()) + " found";
        }
        found_->setText(found);
    }

    // --- doing ------------------------------------------------------------------------------------

    bool CodePane::open(const std::string& path, const std::optional<TextPosition>& at)
    {
        std::string problem;
        if (code_.open(path, at, &problem) == nullptr)
        {
            if (onProblem) { onProblem("The file was not opened.", problem); }
            return false;
        }
        view_->requestFocus();
        return true;
    }

    TextSearch CodePane::search() const { return {.text = findBar_->isVisible() ? find_->getText() : std::string{}, .matchCase = matchCase_->isSelected()}; }

    void CodePane::find()
    {
        const CodeFile* file = code_.active();
        findBar_->setVisible(true);
        findBar_->setManaged(true);
        if (file != nullptr && file->cursor.hasSelection() && file->cursor.selection().start.line == file->cursor.selection().end.line) { find_->setText(file->cursor.selectedText()); }
        view_->mark(search());
        statusShown_.clear();
        find_->requestFocus();
        find_->selectAll();
    }

    void CodePane::closeFind()
    {
        findBar_->setVisible(false);
        findBar_->setManaged(false);
        view_->mark({});
        view_->requestFocus();
    }

    void CodePane::findInFiles()
    {
        const CodeFile* file = code_.active();
        if (file != nullptr && file->cursor.hasSelection()) { const std::string text = file->cursor.selectedText(); everywhere_->setText(text.substr(0, text.find('\n'))); }
        everywhere_->requestFocus();
        everywhere_->selectAll();
    }

    void CodePane::findNext(bool backward)
    {
        CodeFile* file = code_.active();
        if (file == nullptr || find_->getText().empty()) { return; }
        const TextRange now = file->cursor.selection();
        auto found = file->text.find(search(), backward ? now.start : now.end, backward);
        if (!found) { found = file->text.find(search(), backward ? file->text.end() : TextPosition{}, backward); }
        if (found) { file->cursor.select(*found); view_->reveal(true); statusShown_.clear(); }
    }

    void CodePane::replaceOne()
    {
        CodeFile* file = code_.active();
        if (file == nullptr || file->readOnly) { return; }
        const TextRange now = file->cursor.selection();
        const auto here = file->text.find(search(), now.start);
        if (here && *here == now && !now.isEmpty()) { file->cursor.insert(replace_->getText()); }
        findNext(false);
    }

    void CodePane::replaceAll()
    {
        CodeFile* file = code_.active();
        if (file == nullptr || file->readOnly || find_->getText().empty()) { return; }
        const std::vector<TextRange> all = file->text.findAll(search());
        file->text.beginGroup();
        // From the end, so that the places before stay where they are.
        for (auto one = all.rbegin(); one != all.rend(); ++one) { (void)file->text.replace(*one, replace_->getText()); }
        file->text.endGroup();
        file->cursor.place(file->cursor.caret());
        statusShown_.clear();
    }

    void CodePane::goToLine()
    {
        CodeFile* file = code_.active();
        if (file == nullptr) { return; }
        auto line = field("code-line", "Line", 6);
        auto* raw = line.get();
        // Making the tabs anew takes the field away.
        line->setOnKeyPressed([this, raw](KeyEvent& event) {
            if (event.getCode() == KeyCode::ESCAPE) { event.consume(); tabsShown_.clear(); view_->requestFocus(); return; }
            if (event.getCode() != KeyCode::ENTER) { return; }
            event.consume();
            const std::string text = raw->getText();
            std::size_t wanted = 0;
            std::from_chars(text.data(), text.data() + text.size(), wanted);
            if (CodeFile* now = code_.active(); now != nullptr && wanted > 0) { now->cursor.place({std::min(wanted, now->text.lineCount()) - 1, 0}); view_->reveal(true); }
            tabsShown_.clear();
            view_->requestFocus();
        });
        tabs_->getChildren().add(line);
        line->requestFocus();
    }
}
