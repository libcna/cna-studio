// SPDX-License-Identifier: MS-PL
#include "Style.hpp"

#include <utility>

namespace CNA::Studio::Editor
{
    std::string styleSheet(bool light)
    {
        constexpr const char* kStyle = R"css(
.root {
    -fx-base: #3a3f47;
    -fx-hover-base: #464c56;
    -fx-background: #25282d;
    -fx-control-inner-background: #1d2024;
    -fx-control-inner-background-alt: #202328;
    -fx-accent: #3f7fbf;
    -fx-default-button: #35618c;
    -fx-focus-color: #4f93d6;
    -fx-faint-focus-color: #4f93d630;
    -fx-selection-bar-non-focused: #3b4654;
    -fx-font-size: 12px;
}
.split-pane, .split-pane > * { -fx-background-color: transparent; }
.split-pane-divider { -fx-background-color: #17191c; -fx-padding: 0 2 0 2; }
.panel, .tab-pane, .scroll-pane, .menu-bar, .toolbar, .status-bar { -fx-background-color: -fx-background; }
.toolbar { -fx-padding: 4 8 4 8; -fx-border-color: transparent transparent #17191c transparent; }
.status-bar { -fx-padding: 3 8 3 8; -fx-border-color: #17191c transparent transparent transparent; }
.status-bar .label:problem { -fx-text-fill: #ff8a80; }
.panel-head { -fx-padding: 4 6 4 8; }
.panel-title, .component-title { -fx-font-weight: bold; }
.tree-view, .list-view { -fx-background-color: -fx-control-inner-background; -fx-border-width: 0; }
.tree-cell:off { -fx-opacity: 0.5; }
.tree-cell:drop { -fx-background-color: #35618c; }
.inspector { -fx-padding: 8; -fx-background-color: -fx-background; }
.component-header { -fx-background-color: #31353c; -fx-background-radius: 3; -fx-padding: 3 4 3 8; }
.component-body { -fx-padding: 2 0 6 4; }
.property-name { -fx-text-fill: #b8bec8; }
.property-name:mixed { -fx-text-fill: #ffb070; }
.grip { -fx-text-fill: #8a93a0; }
.hint { -fx-text-fill: #8a93a0; }
.problem { -fx-text-fill: #ffb070; }
.button.flat { -fx-background-color: transparent; -fx-padding: 1 5 1 5; -fx-text-fill: #9aa3b0; }
.button.flat:hover { -fx-background-color: #454b55; -fx-background-radius: 3; }
.toggle-button:selected { -fx-color: #3f7fbf; }
.text-field { -fx-prompt-text-fill: #7f8896; }
.code-tabs { -fx-padding: 3 4 0 4; -fx-background-color: #1d2024; }
.code-tab { -fx-background-color: transparent; -fx-padding: 4 4 4 10; -fx-text-fill: #9aa3b0; }
.code-tab:selected { -fx-background-color: #1b1e22; -fx-text-fill: #e4e8ee; -fx-border-color: #4f93d6 transparent transparent transparent; }
.code-foot { -fx-padding: 3 8 3 8; -fx-background-color: -fx-background; }
.code-foot .label:problem { -fx-text-fill: #ff8a80; }
.dock-mark { -fx-background-color: #3f7fbf60; -fx-border-color: #4f93d6; }
.floating { -fx-background-color: -fx-background; -fx-border-color: #4f93d6; -fx-border-width: 1; }
.floating-head { -fx-background-color: #31353c; -fx-padding: 3 4 3 8; }
.dock-title { -fx-padding: 0 2 0 2; }
.asset-letters { -fx-background-color: #31353c; -fx-background-radius: 3; -fx-min-width: 26; -fx-min-height: 26; -fx-alignment: center; -fx-font-size: 11px; -fx-text-fill: #b8bec8; }
.list-cell:missing { -fx-opacity: 0.5; }
.recent { -fx-alignment: center-left; }
.start-title { -fx-font-size: 28px; -fx-font-weight: bold; }
)css";
        std::string style = kStyle;
        if (light)
        {
            // Every colour of the dark sheet has its light one here.
            constexpr std::pair<const char*, const char*> kLight[] = {
                {"#3a3f47", "#e4e7eb"}, {"#464c56", "#d6dbe1"}, {"#25282d", "#f3f4f6"}, {"#1d2024", "#ffffff"}, {"#202328", "#f7f8fa"}, {"#3f7fbf", "#4b8fd1"}, {"#35618c", "#9cc4ea"},
                {"#3b4654", "#d5dfea"}, {"#17191c", "#c9ced5"}, {"#31353c", "#e3e6eb"}, {"#b8bec8", "#424a55"}, {"#ffb070", "#a35200"}, {"#ff8a80", "#b3261e"}, {"#8a93a0", "#626c79"},
                {"#9aa3b0", "#566070"}, {"#454b55", "#d6dbe1"}, {"#7f8896", "#737d8a"}, {"#1b1e22", "#fbfbfc"}, {"#e4e8ee", "#1f242b"}, {"#4f93d6", "#2f74b8"}};
            for (const auto& [from, to] : kLight) { for (std::size_t at = 0; (at = style.find(from, at)) != std::string::npos; at += 7) { style.replace(at, 7, to); } }
        }
        std::string address = "data:text/css,";
        for (const char c : style) { if (c == '%') { address += "%25"; } else { address += c; } }
        return address;
    }
}
