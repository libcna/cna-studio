// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/util/Subscription.hpp>

#include "CodeView.hpp"

namespace CNA::Studio::Editor
{
    /** @brief The Code mode: the project's files, a tab for each open one, the text, and finding. */
    class CodePane
    {
    public:
        explicit CodePane(CodeWorkspace& code);

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Node>& node() const { return node_; }
        [[nodiscard]] CodeView& view() { return *view_; }
        /** @brief Shows what changed. Once per frame while it is seen. */
        void update();
        /** @brief Opens a file and gives its text the keyboard. */
        bool open(const std::string& path, const std::optional<TextPosition>& at = {});
        void find();
        void findInFiles();

        /** @brief Closing a tab with unsaved changes; the window has the dialog. */
        std::function<void(CodeFile& file)> onCloseModified;
        std::function<void()> onSave;
        std::function<void(const std::string& title, const std::string& text)> onProblem;

    private:
        struct Row { std::string file; std::optional<TextRange> range; };

        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildFiles();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildFindBar();
        void refreshTabs();
        void refreshList();
        void refreshStatus();
        void findNext(bool backward);
        void replaceOne();
        void replaceAll();
        void closeFind();
        void goToLine();
        [[nodiscard]] TextSearch search() const;

        CodeWorkspace& code_;
        std::shared_ptr<cnaui::scene::Node> node_;
        std::shared_ptr<CodeView> view_;
        std::shared_ptr<cnaui::scene::layout::HBox> tabs_, findBar_;
        std::shared_ptr<cnaui::scene::control::TextField> filter_, everywhere_, find_, replace_;
        std::shared_ptr<cnaui::scene::control::CheckBox> matchCase_;
        std::shared_ptr<cnaui::scene::control::Label> place_, message_, found_;
        std::shared_ptr<cnaui::scene::control::ListView<std::string>> list_;
        std::vector<Row> rows_;
        std::vector<std::string> files_;
        std::string tabsShown_, listShown_, statusShown_;
        std::uint64_t seen_ = 0;
        std::chrono::steady_clock::time_point nextLook_;
        std::vector<cnaui::util::ScopedSubscription> subscriptions_;
    };
}
