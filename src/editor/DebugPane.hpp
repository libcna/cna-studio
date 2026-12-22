// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/TreeView.hpp>
#include <CNAUI/util/Subscription.hpp>

#include "CNA/Studio/Editor/CodeWorkspace.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"

namespace CNA::Studio::Editor
{
    /** @brief A variable, or an expression the user watches. */
    struct DebugRow
    {
        std::string path;  ///< From the outermost, to find it again after a step.
        std::string name, value, type;
        std::int64_t parts = 0;
        bool watched = false;
        [[nodiscard]] std::string toString() const { return name.empty() ? value : name + " = " + value; }
        friend bool operator==(const DebugRow&, const DebugRow&) = default;
    };

    /** @brief The game under the debugger: how to go on, the calls that led here, and what the variables hold. */
    class DebugPane
    {
    public:
        DebugPane(EditorSession& session, CodeWorkspace& code);

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Node>& node() const { return node_; }
        /** @brief Once per frame. */
        void update();
        /** @brief Called when the game has stopped, and when another call is chosen, if there is a source file for it. */
        std::function<void(const std::string& path, const TextPosition& at)> onShow;
        /** @brief Called when the game has stopped, before that. */
        std::function<void()> onHalted;

    private:
        using Item = std::shared_ptr<cnaui::scene::control::TreeItem<DebugRow>>;

        void goTo(std::size_t frame);
        void fillVariables();
        void fill(const Item& parent, const std::vector<DebugVariable>& variables, const std::string& path);
        /** @brief Asks for what @p item consists of when it is first opened. */
        void open(const Item& item);
        [[nodiscard]] Item itemOf(const DebugVariable& variable, const std::string& path, bool watched = false);
        [[nodiscard]] std::string status() const;
        [[nodiscard]] std::string shortPath(const std::string& path) const;

        EditorSession& session_;
        CodeWorkspace& code_;
        std::shared_ptr<cnaui::scene::Node> node_;
        std::shared_ptr<cnaui::scene::control::Label> status_;
        std::shared_ptr<cnaui::scene::control::Button> resume_, pause_, over_, into_, out_;
        std::shared_ptr<cnaui::scene::control::CheckBox> exceptions_;
        std::shared_ptr<cnaui::scene::control::ListView<std::string>> calls_;
        std::shared_ptr<cnaui::scene::control::TreeView<DebugRow>> variables_;
        std::shared_ptr<cnaui::scene::control::TextField> watch_;
        std::vector<std::string> watched_;
        std::set<std::string> opened_;
        std::uint64_t seen_ = 0;
        std::size_t frame_ = 0;
        std::uint64_t shown_ = 0;  ///< The halt that is shown, or 0.
        std::optional<std::chrono::steady_clock::time_point> since_;
        bool syncing_ = false;
        cnaui::util::ScopedSubscription selection_;
    };
}
