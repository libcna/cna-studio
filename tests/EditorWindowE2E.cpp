// SPDX-License-Identifier: MS-PL
//
// The editor's window, used as a person uses it: the X server moves the pointer and presses the keys,
// so everything between the screen and the scene file is tried. Needs a display of its own, for a
// screen has one pointer and one keyboard focus; CTest gives it one with xvfb-run.
//
//   cna-studio-editor-e2e SCENARIO --work-dir=<directory> [--examples=<directory>] [--graphics=NAME]
//
// The scenario runs in a thread of its own. It reads the editor only through ask() and until(), which
// run in the editor's thread between two frames.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

#include <CNAUI/scene/control/TextArea.hpp>
#include <CNAUI/scene/Parent.hpp>
#include <CNAUI/scene/control/Labeled.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/stage/Window.hpp>

#include "../gameplay/tests/AnimatedModel.hpp"
#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/GraphicsRendererType.hpp"
#include "CNA/Studio/Core/UserPaths.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Plugins/Plugin.hpp"
#include "CNA/Studio/Project/Cpp/CppGameplayProject.hpp"
#include "CNA/Studio/Plugins/PluginStartup.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneLock.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "EditorGame.hpp"

// Last: Xlib defines words such as None and Bool as macros.
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#undef None
#undef Bool
#undef Status
#undef Success

#include <csignal>
#include <spawn.h>
#include <sys/wait.h>

using namespace CNA::Studio;
using namespace CNA::Studio::Editor;
namespace fs = std::filesystem;

namespace
{
    struct Failure { std::string what; };

    std::string read(const fs::path& path)
    {
        std::ifstream stream{path, std::ios::binary};
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }

    class Hand
    {
    public:
        Hand(EditorGame& editor, fs::path shots) : editor_(editor), shots_(std::move(shots)), display_(XOpenDisplay(nullptr))
        {
            if (display_ == nullptr) { throw std::runtime_error{"no X display"}; }
        }
        ~Hand() { XCloseDisplay(display_); }

        /** @brief In the editor's thread, once per frame. */
        void frame()
        {
            const std::lock_guard lock{mutex_};
            const auto now = std::chrono::steady_clock::now();
            frameTimes_.push_back(std::chrono::duration<double, std::milli>(now - lastFrame_).count());
            lastFrame_ = now;
            if (work_ && work_()) { work_ = nullptr; done_.notify_all(); }
        }

        void until(const std::string& what, std::function<bool()> condition, int seconds = 10)
        {
            std::unique_lock lock{mutex_};
            work_ = std::move(condition);
            if (!done_.wait_for(lock, std::chrono::seconds{seconds}, [this] { return work_ == nullptr; }))
            {
                work_ = nullptr;
                lock.unlock();
                shoot("failed");
                throw Failure{what};
            }
            std::cout << "ok: " << what << std::endl;
        }

        template <typename Question>
        auto ask(Question question)
        {
            std::optional<decltype(question())> answer;
            std::unique_lock lock{mutex_};
            work_ = [&] { answer = question(); return true; };
            if (!done_.wait_for(lock, std::chrono::seconds{20}, [this] { return work_ == nullptr; })) { work_ = nullptr; throw Failure{"the editor draws no frames"}; }
            return *answer;
        }

        /** @brief Milliseconds from frame to frame since the last call. */
        std::vector<double> takeFrameTimes() { return ask([this] { return std::exchange(frameTimes_, {}); }); }
        void wheel(int notches) { for (int i = 0; i < std::abs(notches); ++i) { button(notches > 0 ? 5 : 4, true); button(notches > 0 ? 5 : 4, false); } }
        void frames(int count) { for (int i = 0; i < count; ++i) { (void)ask([] { return 0; }); } }
        void shoot(const std::string& name)
        {
            const std::string why = ask([&] { return editor_.capture((shots_ / (name + ".png")).string()); });
            if (!why.empty()) { std::cerr << "no picture '" << name << "': " << why << std::endl; }
        }

        // --- finding ---

        using Point = std::pair<double, double>;
        using Test = std::function<bool(const cnaui::scene::Node&)>;

        /** @brief Among everything shown, dialogs and menus included. The last one is in front. */
        static const cnaui::scene::Node* search(const Test& test)
        {
            const cnaui::scene::Node* found = nullptr;
            const auto look = [&](const cnaui::scene::Node& node, const auto& self) -> void {
                if (!node.isVisible()) { return; }
                if (test(node)) { found = &node; }
                if (const auto* parent = dynamic_cast<const cnaui::scene::Parent*>(&node))
                {
                    for (const auto& child : parent->getChildrenUnmodifiable().asVector()) { self(*child, self); }
                }
            };
            for (const cnaui::stage::Window* window : cnaui::stage::Window::getWindows().asVector())
            {
                if (window->isShowing() && window->getScene()) { look(*window->getScene()->getRoot(), look); }
            }
            return found;
        }
        static Test id(std::string wanted) { return [wanted = std::move(wanted)](const cnaui::scene::Node& node) { return node.getId() == wanted; }; }
        static Test text(std::string wanted)
        {
            return [wanted = std::move(wanted)](const cnaui::scene::Node& node) {
                const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
                return labeled != nullptr && labeled->getText() == wanted;
            };
        }
        static std::string textIn(const std::string& field)
        {
            const auto* node = dynamic_cast<const cnaui::scene::control::TextField*>(search(id(field)));
            return node != nullptr ? node->getText() : "(no field)";
        }

        /** @brief Waits until it is shown and has stopped moving, and says where its middle is. */
        Point find(const std::string& name, const Test& test)
        {
            Point at{-1, -1}, before{-2, -2};
            until("'" + name + "' is shown", [&] {
                const cnaui::scene::Node* node = search(test);
                if (node == nullptr) { return false; }
                const auto area = node->localToScreen(node->getLayoutBounds());
                before = std::exchange(at, {area.getMinX() + area.getWidth() / 2, area.getMinY() + area.getHeight() / 2});
                return at == before && area.getWidth() > 0;
            });
            return at;
        }

        // --- doing ---

        /** @brief The newest window on the screen besides the editor's. */
        ::Window otherWindow()
        {
            ::Window found = 0;
            for (int i = 0; i < 200 && found == 0; ++i)
            {
                ::Window root = 0, parent = 0;
                ::Window* children = nullptr;
                unsigned count = 0;
                XQueryTree(display_, DefaultRootWindow(display_), &root, &parent, &children, &count);
                for (unsigned k = 0; k < count; ++k)
                {
                    XWindowAttributes about;
                    if (XGetWindowAttributes(display_, children[k], &about) != 0 && about.map_state == IsViewable && about.width > 200 && children[k] != window_) { found = children[k]; }
                }
                if (children != nullptr) { XFree(children); }
                std::this_thread::sleep_for(std::chrono::milliseconds{50});
            }
            if (found == 0) { shoot("failed"); throw Failure{"no window appears"}; }
            return found;
        }
        /** @brief What a window manager would do on a click; there is none here. */
        void focus(::Window window)
        {
            XRaiseWindow(display_, window);
            XSetInputFocus(display_, window, RevertToParent, CurrentTime);
            XSync(display_, False);
            frames(3);
        }
        void focusWindow()
        {
            if (window_ == 0) { window_ = otherWindow(); }
            focus(window_);
        }
        /** @brief What a window manager sends when its close button is pressed. */
        void pressClose(::Window window = 0)
        {
            XEvent event{};
            event.xclient.type = ClientMessage;
            event.xclient.window = window != 0 ? window : window_;
            event.xclient.message_type = XInternAtom(display_, "WM_PROTOCOLS", False);
            event.xclient.format = 32;
            event.xclient.data.l[0] = static_cast<long>(XInternAtom(display_, "WM_DELETE_WINDOW", False));
            event.xclient.data.l[1] = CurrentTime;
            XSendEvent(display_, event.xclient.window, False, NoEventMask, &event);
            XSync(display_, False);
        }
        std::string titleOf(::Window window)
        {
            char* name = nullptr;
            if (XFetchName(display_, window, &name) == 0 || name == nullptr) { return {}; }
            std::string title{name};
            XFree(name);
            return title;
        }
        /** @brief Drops a file as a file manager does: the source's side of the XDND protocol. */
        void dropFile(const fs::path& path, Point at)
        {
            const auto atom = [this](const char* name) { return XInternAtom(display_, name, False); };
            const ::Window source = XCreateSimpleWindow(display_, DefaultRootWindow(display_), 0, 0, 10, 10, 0, 0, 0);
            XSetSelectionOwner(display_, atom("XdndSelection"), source, CurrentTime);
            const auto send = [&](const char* type, std::array<long, 4> rest) {
                XEvent event{};
                event.xclient.type = ClientMessage;
                event.xclient.window = window_;
                event.xclient.message_type = atom(type);
                event.xclient.format = 32;
                event.xclient.data.l[0] = static_cast<long>(source);
                for (std::size_t i = 0; i < rest.size(); ++i) { event.xclient.data.l[i + 1] = rest[i]; }
                XSendEvent(display_, window_, False, NoEventMask, &event);
                XSync(display_, False);
            };
            const auto answer = [&](int type, const char* message) {
                for (int i = 0; i < 400; ++i)
                {
                    XEvent event;
                    while (XCheckTypedWindowEvent(display_, source, type, &event) != 0)
                    {
                        if (type == SelectionRequest || event.xclient.message_type == atom(message)) { return event; }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds{10});
                }
                throw Failure{std::string{"no answer to the drop: "} + message};
            };
            int x = 0, y = 0;
            ::Window child = 0;
            XTranslateCoordinates(display_, window_, DefaultRootWindow(display_), 0, 0, &x, &y, &child);
            const double scale = ask([this] { return editor_.ui().getUiScale(); });
            x += static_cast<int>(at.first * scale);
            y += static_cast<int>(at.second * scale);
            send("XdndEnter", {5L << 24, static_cast<long>(atom("text/uri-list")), 0, 0});
            send("XdndPosition", {0, static_cast<long>(x) << 16 | y, CurrentTime, static_cast<long>(atom("XdndActionCopy"))});
            if ((answer(ClientMessage, "XdndStatus").xclient.data.l[1] & 1) == 0) { throw Failure{"the drop is refused"}; }
            send("XdndDrop", {0, CurrentTime, 0, 0});
            const XSelectionRequestEvent asked = answer(SelectionRequest, "its contents").xselectionrequest;
            const std::string list = "file://" + path.string() + "\r\n";
            XChangeProperty(display_, asked.requestor, asked.property, asked.target, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(list.data()), static_cast<int>(list.size()));
            XEvent reply{};
            reply.xselection.type = SelectionNotify;
            reply.xselection.requestor = asked.requestor;
            reply.xselection.selection = asked.selection;
            reply.xselection.target = asked.target;
            reply.xselection.property = asked.property;
            reply.xselection.time = asked.time;
            XSendEvent(display_, asked.requestor, False, NoEventMask, &reply);
            XSync(display_, False);
            (void)answer(ClientMessage, "XdndFinished");
            XDestroyWindow(display_, source);
        }
        /** @brief In the interface's units, so that as much fits in on every screen. */
        void resizeWindow(unsigned width, unsigned height)
        {
            const auto scale = static_cast<unsigned>(std::lround(ask([this] { return editor_.ui().getUiScale() / editor_.session().preferences().uiScale; })));
            XResizeWindow(display_, window_, width * scale, height * scale);
            XSync(display_, False);
        }

        void move(Point at)
        {
            int x = 0, y = 0;
            ::Window child = 0;
            XTranslateCoordinates(display_, window_, DefaultRootWindow(display_), 0, 0, &x, &y, &child);
            const double scale = ask([this] { return editor_.ui().getUiScale(); });
            XTestFakeMotionEvent(display_, -1, x + static_cast<int>(std::lround(at.first * scale)), y + static_cast<int>(std::lround(at.second * scale)), CurrentTime);
            XSync(display_, False);
            frames(2);
        }
        void button(unsigned which, bool down) { XTestFakeButtonEvent(display_, which, down ? True : False, CurrentTime); XSync(display_, False); frames(2); }
        void click(Point at, unsigned which = 1) { move(at); button(which, true); button(which, false); }
        void click(const std::string& node) { click(find(node, id(node))); }
        void clickText(const std::string& label) { click(find(label, text(label))); }
        void drag(Point from, Point to)
        {
            move(from);
            button(1, true);
            for (int i = 1; i <= 5; ++i) { move({from.first + (to.first - from.first) * i / 5, from.second + (to.second - from.second) * i / 5}); }
            button(1, false);
        }
        /** @param keys Such as "ctrl+shift+z". */
        void press(const std::string& keys)
        {
            std::vector<KeySym> all;
            std::istringstream parts{keys};
            for (std::string part; std::getline(parts, part, '+');)
            {
                all.push_back(part == "ctrl" ? XK_Control_L : part == "shift" ? XK_Shift_L : part == "alt" ? XK_Alt_L : part == "slash" ? XK_slash : XStringToKeysym(part.c_str()));
            }
            for (const KeySym key : all) { hold(key, true); }
            frames(2);
            for (auto key = all.rbegin(); key != all.rend(); ++key) { hold(*key, false); }
            frames(2);
        }
        void hold(KeySym key, bool down) { XTestFakeKeyEvent(display_, XKeysymToKeycode(display_, key), down ? True : False, CurrentTime); XSync(display_, False); }
        void type(const std::string& characters)
        {
            for (const char c : characters)
            {
                const KeySym key = static_cast<KeySym>(static_cast<unsigned char>(c));
                const KeyCode code = XKeysymToKeycode(display_, key);
                const bool shifted = XkbKeyOf(code) != key;
                if (shifted) { hold(XK_Shift_L, true); }
                hold(key, true);
                hold(key, false);
                if (shifted) { hold(XK_Shift_L, false); }
                frames(1);
            }
        }
        /** @brief Replaces what a field holds. */
        void fill(const std::string& field, const std::string& characters)
        {
            click(field);
            press("ctrl+a");
            type(characters);
            press("Return");
        }

        EditorGame& editor() { return editor_; }

    private:
        KeySym XkbKeyOf(KeyCode code)
        {
            int per = 0;
            KeySym* all = XGetKeyboardMapping(display_, code, 1, &per);
            const KeySym plain = per > 0 ? all[0] : 0;
            XFree(all);
            return plain;
        }

        EditorGame& editor_;
        std::vector<double> frameTimes_;
        std::chrono::steady_clock::time_point lastFrame_ = std::chrono::steady_clock::now();
        fs::path shots_;
        Display* display_;
        ::Window window_ = 0;
        std::mutex mutex_;
        std::condition_variable done_;
        std::function<bool()> work_;
    };

    // --- what the scenarios look at -----------------------------------------------------------------

    const StudioEntity* named(EditorGame& editor, const std::string& name)
    {
        for (const StudioEntity& entity : editor.session().scene().getEntities()) { if (entity.getName() == name) { return &entity; } }
        return nullptr;
    }
    StudioVector3 vectorOf(EditorGame& editor, const std::string& name, const char* property)
    {
        const StudioEntity* entity = named(editor, name);
        return entity == nullptr ? StudioVector3{} : entity->findComponent(BuiltinComponentIds::kTransform)->getProperty(property).get<StudioVector3>();
    }
    std::string selected(EditorGame& editor)
    {
        const StudioEntity* entity = editor.session().scene().findEntity(editor.session().studio().getPrimarySelection());
        return entity != nullptr ? entity->getName() : std::string{};
    }
    /** @brief Where a point of the scene is on the screen. */
    Hand::Point onScreen(EditorGame& editor, const StudioVector3& at)
    {
        const auto pixel = CNA::Gameplay::project(editor.view().camera(), CNA::Gameplay::toRender(editor.view().world(), at), editor.view().size());
        const auto area = editor.window().viewArea();
        return pixel ? Hand::Point{area.getMinX() + pixel->x, area.getMinY() + pixel->y} : Hand::Point{-1, -1};
    }
    bool near(float a, float b, float slack = 0.02f) { return std::fabs(a - b) <= slack; }

    /** @brief Milestone 1: a 3D scene and a 2D one, selected from both sides, edited, undone, saved, reopened. */
    void editing(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const std::string scenePath = hand.ask([&] { return editor.session().studio().getScenePath(); });
        hand.until("the cube is there", [&] { return named(editor, "Cube") != nullptr; });

        hand.click(hand.ask([&] { return onScreen(editor, {0.0f, 0.5f, 0.0f}); }));
        hand.until("a click in the picture selects the cube", [&] { return selected(editor) == "Cube"; });
        hand.until("the Inspector shows it", [&] { return Hand::textIn("entity-name") == "Cube" && Hand::textIn("CNA.Transform/position/Y") == "0.5"; });

        hand.fill("CNA.Transform/scale/Y", "2.5");
        // Nothing happens: the picture stays as it is, and the window is drawn a few times a second.
        std::this_thread::sleep_for(std::chrono::milliseconds{800});
        const int before = hand.ask([&] { return editor.pictures(); });
        const auto since = std::chrono::steady_clock::now();
        hand.frames(5);
        const double each = std::chrono::duration<double>(std::chrono::steady_clock::now() - since).count() / 5.0;
        std::cout << "at rest: " << each * 1000.0 << " ms between frames" << std::endl;
        hand.until("the editor rests when nothing happens", [&] { return each > 0.05 && editor.pictures() == before; });

        hand.until("a typed value is in the scene", [&] { return near(vectorOf(editor, "Cube", "scale").y, 2.5f); });
        hand.shoot("edited");

        // The shaft of the gizmo's X arrow, two units along.
        const auto [grip, goal] = hand.ask([&] {
            const Hand::Point centre = onScreen(editor, {0.0f, 0.5f, 0.0f}), one = onScreen(editor, {1.0f, 0.5f, 0.0f}), two = onScreen(editor, {2.0f, 0.5f, 0.0f});
            const double length = std::hypot(one.first - centre.first, one.second - centre.second);
            const Hand::Point from{centre.first + (one.first - centre.first) * 55 / length, centre.second + (one.second - centre.second) * 55 / length};
            return std::pair{from, Hand::Point{from.first + two.first - centre.first, from.second + two.second - centre.second}};
        });
        hand.drag(grip, goal);
        hand.until("the gizmo moves it along one axis", [&] {
            const StudioVector3 at = vectorOf(editor, "Cube", "position");
            return at.x > 1.0f && near(at.y, 0.5f, 0.0001f) && near(at.z, 0.0f, 0.0001f);
        });
        const float moved = hand.ask([&] { return vectorOf(editor, "Cube", "position").x; });
        hand.press("ctrl+z");
        hand.until("one undo takes the whole drag back", [&] { return near(vectorOf(editor, "Cube", "position").x, 0.0f, 0.0001f) && near(vectorOf(editor, "Cube", "scale").y, 2.5f); });
        hand.press("ctrl+shift+z");
        hand.until("and redo brings it", [&] { return near(vectorOf(editor, "Cube", "position").x, moved, 0.0001f); });

        // Two at once: the second keeps its own height.
        const float floorY = hand.ask([&] { return vectorOf(editor, "Floor", "position").y; });
        hand.hold(XK_Control_L, true);
        hand.clickText("Floor");
        hand.hold(XK_Control_L, false);
        hand.until("Ctrl adds the floor to the selection", [&] { return editor.session().studio().getSelection().size() == 2 && Hand::textIn("entity-name") == "2 entities"; });
        hand.fill("CNA.Transform/position/Z", "1.5");
        hand.until("a value typed for two is given to both", [&] {
            const StudioVector3 cube = vectorOf(editor, "Cube", "position"), floor = vectorOf(editor, "Floor", "position");
            return near(cube.z, 1.5f) && near(floor.z, 1.5f) && near(cube.x, moved, 0.0001f) && near(floor.x, 0.0f) && near(floor.y, floorY);
        });
        hand.shoot("several");
        hand.click("undo");  // Ctrl+Z would be the field's, which still has the keyboard.
        hand.until("in one step", [&] { return near(vectorOf(editor, "Cube", "position").z, 0.0f) && near(vectorOf(editor, "Floor", "position").z, 0.0f); });
        hand.clickText("E_ntity");
        hand.click("layers");
        hand.click("layer-name");
        hand.type("Front");
        hand.click("layer-add");
        hand.click("layer-collides/Default");  // The new one is chosen.
        hand.shoot("layers");
        hand.clickText("OK");
        hand.until("and passes through the other", [&] { return editor.session().studio().getProject().getSeparateLayers() == Project::LayerPairs{{"Front", "Default"}}; });
        hand.until("the project has another layer", [&] { return editor.session().studio().getProject().getLayers() == std::vector<std::string>{"Default", "Front"}; });
        hand.clickText("Cube");
        hand.until("the cube alone is selected", [&] { return selected(editor) == "Cube" && editor.session().studio().getSelection().size() == 1; });

        hand.click("add-component");
        hand.clickText("Physics");
        hand.click("add/CNA.Joint");
        hand.until("a joint is added with a body and its shape", [&] {
            const StudioEntity* cube = named(editor, "Cube");
            return cube->findComponent(BuiltinComponentIds::kJoint) != nullptr && cube->findComponent(BuiltinComponentIds::kRigidBody) != nullptr && cube->findComponent(BuiltinComponentIds::kBoxCollider) != nullptr;
        });
        hand.frames(5);
        hand.shoot("body");
        hand.click("undo");
        hand.click("add-component");
        hand.clickText("Physics");
        hand.click("add/CNA.Vehicle");
        hand.until("a vehicle is added with a heavy body", [&] {
            const StudioComponent* body = named(editor, "Cube")->findComponent(BuiltinComponentIds::kRigidBody);
            return named(editor, "Cube")->findComponent(BuiltinComponentIds::kVehicle) != nullptr && body != nullptr
                && body->getPropertyOrDefault("mass", editor.session().studio().getComponentRegistry().find(BuiltinComponentIds::kRigidBody)).get<float>() == 1000.0f;
        });
        hand.click("undo");
        hand.click("add-component");
        hand.clickText("Physics");
        hand.click("add/CNA.Wheel");
        hand.until("a wheel is added", [&] { return named(editor, "Cube")->findComponent(BuiltinComponentIds::kWheel) != nullptr; });
        hand.frames(5);
        hand.shoot("wheel");
        hand.click("undo");
        hand.click("add-component");
        hand.clickText("Rendering");
        hand.click("add/CNA.ParticleEmitter");
        hand.until("the particles of what is selected fly in the scene view", [&] {
            std::size_t flying = 0;
            editor.view().world().each<CNA::Gameplay::ParticleEmitter>([&](const CNA::Gameplay::ParticleEmitter& emitter) { flying += emitter.particles().size(); });
            return flying > 10;
        });
        hand.shoot("particles");
        hand.click("undo");
        hand.until("and both go in one step", [&] {
            const StudioEntity* cube = named(editor, "Cube");
            return cube->findComponent(BuiltinComponentIds::kRigidBody) == nullptr && cube->findComponent(BuiltinComponentIds::kBoxCollider) == nullptr;
        });

        hand.press("ctrl+g");
        hand.until("Ctrl+G puts it under a group where it stands", [&] {
            const StudioEntity* cube = named(editor, "Cube");
            return selected(editor) == "Group" && cube->getParentId() == named(editor, "Group")->getId() && near(vectorOf(editor, "Group", "position").x, moved, 0.0001f);
        });
        hand.press("ctrl+shift+g");
        hand.until("and Ctrl+Shift+G takes it out", [&] { return named(editor, "Group") == nullptr && selected(editor) == "Cube" && near(vectorOf(editor, "Cube", "position").x, moved, 0.0001f); });

        const std::size_t steps = hand.ask([&] { return editor.session().studio().getHistory().getCursor(); });
        hand.clickText("History");
        hand.clickText("The scene as it was opened");
        hand.until("a click in the history goes back to the start", [&] { return near(vectorOf(editor, "Cube", "scale").y, 1.0f) && near(vectorOf(editor, "Cube", "position").x, 0.0f, 0.0001f); });
        hand.shoot("history");
        hand.clickText("Ungroup  (undone)");
        hand.until("and forward to the end", [&] { return editor.session().studio().getHistory().getCursor() == steps && near(vectorOf(editor, "Cube", "position").x, moved, 0.0001f); });
        hand.clickText("Assets");

        hand.clickText("Floor");
        hand.until("a click in the tree selects the floor", [&] { return selected(editor) == "Floor" && Hand::textIn("entity-name") == "Floor"; });

        hand.press("ctrl+s");
        hand.until("the scene is saved", [&] { return !editor.session().isModified(); });
        hand.until("reopening shows the same", [&] {
            return editor.session().openScene(scenePath) && near(vectorOf(editor, "Cube", "position").x, moved, 0.0001f) && near(vectorOf(editor, "Cube", "scale").y, 2.5f);
        });

        // Resizing: the picture follows, and pointing still hits what is seen.
        const float width = hand.ask([&] { return editor.view().size().x; });
        hand.resizeWindow(1000, 640);
        hand.until("the picture follows the window", [&] { return editor.view().size().x < width - 50.0f; });
        hand.frames(3);
        hand.click(hand.ask([&] { return onScreen(editor, vectorOf(editor, "Cube", "position")); }));
        hand.until("pointing works after resizing", [&] { return selected(editor) == "Cube"; });
        hand.shoot("resized");

        hand.click("view-menu");
        hand.click("view-top");
        hand.click("view-menu");
        hand.click("view-parallel");
        hand.until("the scene is seen from above, without perspective", [&] {
            const auto camera = editor.view().camera();
            return camera.orthographic && onScreen(editor, {0.0f, 0.0f, 1.0f}).second > onScreen(editor, {0.0f, 0.0f, 0.0f}).second + 10.0 && near(static_cast<float>(onScreen(editor, {0.0f, 3.0f, 0.0f}).second), static_cast<float>(onScreen(editor, {0.0f, 0.0f, 0.0f}).second), 0.1f);
        });
        hand.frames(3);
        hand.shoot("above");
        hand.click(hand.ask([&] { return onScreen(editor, {-3.0f, 0.0f, 3.0f}); }));
        hand.until("and what is clicked there is selected", [&] { return selected(editor) == "Floor"; });

        // The surfaces' own colour, whatever shines on them; the floor's is written in the scene.
        const auto pixel = [&](const char* name, const StudioVector3& place) {
            const Hand::Point at = hand.ask([&] { const Hand::Point p = onScreen(editor, place); return Hand::Point{p.first * editor.ui().getUiScale(), p.second * editor.ui().getUiScale()}; });
            hand.shoot(name);
            const StudioDecodedImage seen = studioDecodeImageFile((work / (std::string{name} + ".png")).string()).image;
            const std::size_t first = (static_cast<std::size_t>(at.second) * seen.width + static_cast<std::size_t>(at.first)) * 4;
            return StudioColor{seen.pixels.at(first), seen.pixels.at(first + 1), seen.pixels.at(first + 2), 255};
        };
        const auto look = [&](const char* menu, const char* item) {
            hand.click("view-menu");
            hand.click(menu);
            hand.click(item);
            hand.frames(3);
        };
        const StudioVector3 place{-3.3f, 0.0f, 3.3f};
        const auto floorColor = hand.ask([&] { return named(editor, "Floor")->findComponent(BuiltinComponentIds::kMeshRenderer)->getProperty("color").get<StudioColor>(); });
        look("surfaces", "surfaces-color");
        const StudioColor own = pixel("color", place);
        std::cout << "the floor is " << int(own.r) << " " << int(own.g) << " " << int(own.b) << ", written " << int(floorColor.r) << " " << int(floorColor.g) << " " << int(floorColor.b) << std::endl;
        hand.until("the colour alone is the one that is written", [&] { return std::abs(own.r - floorColor.r) < 6 && std::abs(own.g - floorColor.g) < 6 && std::abs(own.b - floorColor.b) < 6; });
        look("surfaces", "surfaces-light");
        const StudioColor lit = pixel("light", place);
        hand.until("the light alone has no colour of the floor", [&] { return lit.r > own.r + 40 && std::max({lit.r, lit.g, lit.b}) - std::min({lit.r, lit.g, lit.b}) < 8; });  // The floor's own colour spans 18.
        look("edges", "edges-only");
        const StudioColor through = pixel("edges", place);
        hand.until("between edges alone the background is seen", [&] { return std::abs(through.r - 58) < 25 && std::abs(through.b - 70) < 25 && editor.drawn().meshes == 0; });
        look("edges", "edges-none");
        look("surfaces", "surfaces-picture");

        hand.click("mode-game");
        hand.until("the game's view is shown", [&] { return editor.view().mode() == ViewMode::Game && editor.view().camera().entity != nullptr; });
        hand.frames(2);
        hand.until("with the cube's shadow", [&] { return editor.drawn().shadowCasters == 1; });
        hand.shoot("game");

        // The same with a 2D scene of Studio 1.0.
        hand.until("a 2D project opens", [&] { return editor.session().openProject((work / "HelloSprites" / "HelloSprites.cnaproject").string()) && named(editor, "Player") != nullptr; });
        hand.until("in the 2D view", [&] { return editor.view().mode() == ViewMode::TwoD; });
        hand.frames(3);
        const StudioVector3 player = hand.ask([&] { return vectorOf(editor, "Player", "position"); });
        // Its position is its top left corner.
        hand.click(hand.ask([&] { return onScreen(editor, {player.x + 16.0f, player.y + 16.0f, player.z}); }));
        hand.until("a click selects the sprite", [&] { return selected(editor) == "Player"; });
        const auto [here, there] = hand.ask([&] { return std::pair{onScreen(editor, player), onScreen(editor, {player.x + 100.0f, player.y + 60.0f, player.z})}; });
        hand.drag(here, there);
        hand.until("dragging moves it with the pointer, down being down", [&] {
            const StudioVector3 at = vectorOf(editor, "Player", "position");
            return near(at.x, player.x + 100.0f, 3.0f) && near(at.y, player.y + 60.0f, 3.0f);
        });
        hand.shoot("sprites");

        // The tree: a new name, and a new parent.
        const Hand::Point crate = hand.find("Crate", Hand::text("Crate"));
        hand.click(crate);
        hand.press("F2");
        hand.press("ctrl+a");
        hand.type("Box");
        hand.press("Return");
        hand.until("F2 renames in the tree", [&] { return named(editor, "Box") != nullptr && named(editor, "Crate") == nullptr; });
        const StudioVector3 crateAt = hand.ask([&] { return vectorOf(editor, "Box", "position"); });
        hand.drag(hand.find("Box", Hand::text("Box")), hand.find("Player", Hand::text("Player")));
        hand.until("dropping an entity on another makes it its child", [&] { return named(editor, "Box")->getParentId() == named(editor, "Player")->getId(); });
        hand.press("ctrl+z");
        hand.until("which undo takes back", [&] { return !named(editor, "Box")->getParentId().isValid() && near(vectorOf(editor, "Box", "position").x, crateAt.x); });
    }

    /** @brief Milestone 3: assets are made, imported, dragged into the scene and edited; prefabs follow their instances. */
    void assets(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const fs::path folder = work / "MovingCube" / "Assets";
        const auto database = [&]() -> const AssetDatabase& { return editor.session().studio().getAssets(); };
        const auto rowOf = [&](const std::string& name) { return hand.find(name, [name](const cnaui::scene::Node& node) {
            const auto* cell = dynamic_cast<const cnaui::scene::control::ListCell<AssetRow>*>(&node);
            return cell != nullptr && !cell->isEmpty() && cell->getItem().name == name;
        }); };

        hand.click("asset-new-material");
        hand.until("a new material is selected and shown", [&] { return database().find(editor.session().studio().getSelectedAsset()) != nullptr && Hand::textIn("material/metallic") == "0"; });
        hand.fill("material/metallic", "0.7");
        hand.until("its file has what was typed", [&] {
            MaterialDocument material;
            return loadMaterialDocument(database(), editor.session().studio().getSelectedAsset(), material) == MaterialLoadProblem::None && near(material.metallic, 0.7f);
        });

        // As if another program had exported them.
        fs::create_directories(folder / "Props");
        fs::copy_file(work / "HelloSprites/Assets/Models/Crate.gltf", folder / "Props/Crate.gltf");
        fs::copy_file(work / "HelloSprites/Assets/Textures/player.png", folder / "Props/face.png");
        hand.click(hand.find("the new folder", [](const cnaui::scene::Node& node) {
            const auto* cell = dynamic_cast<const cnaui::scene::control::TreeCell<FolderRow>*>(&node);
            return cell != nullptr && !cell->isEmpty() && cell->getItem().path == "Assets/Props";
        }));
        hand.until("files that appear in the folder are listed", [&] { return database().findByPath("Assets/Props/Crate.gltf") != nullptr && editor.window().assetPane().folder() == "Assets/Props"; });
        hand.until("with a small picture", [&] { return editor.window().assetPane().pictureCount() == 1; });
        hand.shoot("assets");

        const auto ground = [&](float x, float z) { return hand.ask([&] { return onScreen(editor, {x, 0.0f, z}); }); };
        const auto before = hand.ask([&] { return editor.drawn().triangles; });
        hand.drag(rowOf("Crate.gltf"), ground(-2.0f, 1.0f));
        hand.until("a model dropped on the picture stands there", [&] {
            const StudioVector3 at = vectorOf(editor, "Crate", "position");
            return selected(editor) == "Crate" && near(at.x, -2.0f, 0.1f) && near(at.y, 0.0f) && near(at.z, 1.0f, 0.1f);
        });
        hand.until("and is drawn", [&] { return editor.drawn().triangles > before; });
        // It was made for a scene that counts in pixels, and stands over everything.
        for (const char* axis : {"X", "Y", "Z"}) { hand.fill(std::string{"CNA.Transform/scale/"} + axis, "0.02"); }
        const std::size_t plain = hand.ask([&] { return editor.view().guides().size(); });
        hand.click("add-component");
        hand.clickText("Physics");
        hand.click("add/CNA.ModelCollider");
        hand.until("the lines of a model's shape lie on the model", [&] {
            const std::vector<GuideLine> lines = editor.view().guides();
            const CNA::Gameplay::Entity* crate = editor.view().world().find("Crate");
            const auto* shape = crate != nullptr ? crate->get<CNA::Gameplay::ModelCollider>() : nullptr;
            if (shape == nullptr || shape->outline().empty() || lines.size() != plain + shape->outline().size()) { return false; }
            // The collider's are green; those of the selected model's box are not.
            float low = 1000.0f, high = -1000.0f, left = 1000.0f, right = -1000.0f;
            for (const GuideLine& line : lines)
            {
                if (line.inFront || line.color.g < 200 || line.color.r > 150) { continue; }
                for (const StudioVector3& p : {line.from, line.to}) { low = std::min(low, p.y); high = std::max(high, p.y); left = std::min(left, p.x); right = std::max(right, p.x); }
            }
            // The crate is 32 wide and high, and its middle is where it stands.
            const float x = vectorOf(editor, "Crate", "position").x;
            return near(left, x - 0.32f) && near(right, x + 0.32f) && near(low, -0.32f) && near(high, 0.32f);
        });
        hand.shoot("model-collider");

        // A model with a skeleton: its animations are offered by name, and the chosen one plays.
        AnimatedModel::write(folder / "Props/Column.gltf");
        hand.until("a model with animations is listed", [&] { return database().findByPath("Assets/Props/Column.gltf") != nullptr; });
        hand.fill("asset-search", "Column");
        hand.drag(rowOf("Column.gltf"), ground(-2.0f, 2.0f));
        hand.until("and can be placed", [&] { return selected(editor) == "Column"; });
        hand.click("CNA.ModelAnimation/clip");
        hand.clickText("Slide");
        hand.until("one of its animations is chosen", [&] {
            const StudioEntity* column = editor.session().scene().findEntity(editor.session().studio().getPrimarySelection());
            const StudioComponent* animation = column != nullptr ? column->findComponent(BuiltinComponentIds::kModelAnimation) : nullptr;
            return animation != nullptr && animation->getProperty("clip").get<std::string>() == "Slide";
        });
        hand.until("and plays in the scene view", [&] {
            const auto* column = editor.view().world().find("Column");
            const auto at = column != nullptr ? column->get<CNA::Gameplay::ModelAnimation>()->joint("Root") : std::nullopt;
            return at && at->position.x > -1.5f && at->position.x < 1.0f;
        });
        hand.shoot("animated");
        hand.press("Delete");

        hand.fill("asset-search", "New Mat");
        hand.drag(rowOf("New Material.cnamaterial"), hand.ask([&] { return onScreen(editor, {0.0f, 0.5f, 0.0f}); }));
        const auto materialOf = [&](const std::string& name) {
            const StudioComponent* mesh = named(editor, name)->findComponent(BuiltinComponentIds::kMeshRenderer);
            return mesh->getProperty("material").get<PropertyValue::AssetReference>().id;
        };
        const Uuid material = hand.ask([&] { return database().findByPath("Assets/New Material.cnamaterial")->id; });
        hand.until("a material dropped on the cube is the cube's", [&] { return selected(editor) == "Cube" && materialOf("Cube") == material; });

        // The texture goes from the list into the material's field.
        hand.click(rowOf("New Material.cnamaterial"));
        hand.until("the material is shown again", [&] { return Hand::textIn("material/roughness") == "1"; });
        hand.fill("asset-search", "face");
        hand.drag(rowOf("face.png"), hand.find("material/diffuseTexture", Hand::id("material/diffuseTexture")));
        hand.until("a texture dropped on a field is taken", [&] {
            MaterialDocument now;
            return loadMaterialDocument(database(), material, now) == MaterialLoadProblem::None && now.diffuseTexture == database().findByPath("Assets/Props/face.png")->id;
        });
        hand.frames(5);
        hand.shoot("material");

        // A prefab, and an instance that differs.
        hand.click(hand.find("Cube", Hand::text("Cube")), 3);
        hand.clickText("Create Prefab");
        hand.until("the cube is an instance of a new prefab", [&] { return database().findByPath("Assets/Prefabs/Cube.cnaprefab") != nullptr && Hand::search(Hand::id("prefab-state")) != nullptr; });
        hand.fill("asset-search", "Cube");
        hand.drag(rowOf("Cube.cnaprefab"), ground(2.0f, 1.0f));
        const auto count = [&] {
            const auto& all = editor.session().scene().getEntities();
            return std::count_if(all.begin(), all.end(), [&](const StudioEntity& entity) { return getPrefabAssetOf(editor.session().scene(), entity.getId()).isValid(); });
        };
        hand.until("the prefab can be placed", [&] { return count() == 2; });
        const Uuid second = hand.ask([&] { return editor.session().studio().getPrimarySelection(); });
        const auto state = [] {
            const auto* label = dynamic_cast<const cnaui::scene::control::Labeled*>(Hand::search(Hand::id("prefab-state")));
            return label != nullptr ? label->getText() : std::string{};
        };
        const auto scaleOf = [&](const Uuid& id) { return editor.session().scene().findEntity(id)->findComponent(BuiltinComponentIds::kTransform)->getProperty("scale").get<StudioVector3>(); };
        hand.fill("CNA.Transform/scale/Y", "3");
        hand.until("the Inspector tells what differs", [&] { return near(scaleOf(second).y, 3.0f) && state().find("scale") != std::string::npos; });
        hand.shoot("prefab");
        hand.click("prefab-revert");
        hand.until("Revert takes it back", [&] { return near(scaleOf(second).y, 1.0f) && state() == "Like the prefab."; });

        // Names: a dialog of its own window, and the file with its sidecar.
        hand.fill("asset-search", "face");
        hand.click(rowOf("face.png"));
        hand.press("F2");
        (void)hand.find("the question for a name", Hand::id("name"));
        hand.press("ctrl+a");
        hand.type("smile.png");
        hand.press("Return");
        hand.until("F2 renames the asset", [&] { return fs::exists(folder / "Props/smile.png") && !fs::exists(folder / "Props/face.png"); });
        hand.fill("asset-search", "smile");
        hand.click(rowOf("smile.png"));
        hand.press("Delete");
        (void)hand.find("a question", Hand::text("'smile.png' is used. Delete it?"));
        hand.shoot("used");
        hand.press("Escape");
        hand.frames(3);
        hand.until("an asset in use is not deleted without a question", [&] { return fs::exists(folder / "Props/smile.png"); });

        hand.press("ctrl+s");
        hand.until("the scene is saved", [&] { return !editor.session().isModified(); });
    }

    /** @brief What keeps a grown project in order: searching, locking, favourites, lost files, and what is built. */
    void upkeep(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const fs::path folder = work / "MovingCube" / "Assets";
        const auto database = [&]() -> const AssetDatabase& { return editor.session().studio().getAssets(); };
        const auto rowOf = [&](const std::string& name) { return hand.find(name, [name](const cnaui::scene::Node& node) {
            const auto* cell = dynamic_cast<const cnaui::scene::control::ListCell<AssetRow>*>(&node);
            return cell != nullptr && !cell->isEmpty() && cell->getItem().name == name;
        }); };
        const auto entities = [] {
            std::vector<std::string> shown;
            (void)Hand::search([&shown](const cnaui::scene::Node& node) {
                const auto* cell = dynamic_cast<const cnaui::scene::control::TreeCell<EntityRow>*>(&node);
                if (cell != nullptr && !cell->isEmpty()) { shown.push_back(cell->getItem().name); }
                return false;
            });
            return shown;
        };

        // The scene's tree.
        hand.click("tree-search");
        hand.type("cub");
        hand.until("the search leaves what is called so", [&] { return entities() == std::vector<std::string>{"Cube"}; });
        hand.shoot("tree-search");
        hand.press("ctrl+a");
        hand.press("BackSpace");
        hand.until("and all of it without one", [&] { return entities().size() == editor.session().scene().getEntities().size(); });
        hand.click(hand.find("Cube", Hand::text("Cube")));
        hand.until("the cube is selected", [&] { return selected(editor) == "Cube"; });
        hand.press("ctrl+l");
        hand.until("Ctrl+L locks it", [&] { return isEntityLockedItself(*named(editor, "Cube")) && Hand::search(Hand::text("locked")) != nullptr; });
        const Hand::Point cube = hand.ask([&] { return onScreen(editor, vectorOf(editor, "Cube", "position")); });
        hand.click(hand.find("Main Camera", Hand::text("Main Camera")));
        hand.until("another entity is selected", [&] { return selected(editor) == "Main Camera"; });
        hand.click(cube);
        hand.frames(3);
        hand.until("a locked entity is not picked in the picture", [&] { return selected(editor) != "Cube"; });
        hand.click(hand.find("Cube", Hand::text("Cube")));
        hand.press("ctrl+l");
        hand.press("ctrl+h");
        hand.until("Ctrl+H hides the unlocked cube", [&] { return !isEntityLockedItself(*named(editor, "Cube")) && !named(editor, "Cube")->isEnabled(); });
        hand.press("ctrl+h");
        hand.until("and shows it", [&] { return named(editor, "Cube")->isEnabled(); });
        // What a key does again while it is held, and what it does not.
        const auto copies = [&] { return editor.session().scene().getEntities().size(); };
        const std::size_t single = hand.ask(copies);
        hand.hold(XK_Control_L, true);
        hand.hold(XK_d, true);
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{1200}; std::chrono::steady_clock::now() < end;) { hand.frames(1); }
        hand.hold(XK_d, false);
        hand.until("a held Ctrl+D makes one copy", [&] { return copies() == single + 1; });
        hand.hold(XK_Control_L, false);
        hand.press("ctrl+h");
        hand.press("ctrl+h");
        hand.hold(XK_Control_L, true);
        hand.hold(XK_z, true);
        hand.until("a held Ctrl+Z undoes more than one step", [&] { return copies() == single; });
        hand.hold(XK_z, false);
        hand.hold(XK_Control_L, false);
        hand.frames(2);
        hand.click(hand.find("Cube", Hand::text("Cube")));

        // A value goes from one entity to another.
        hand.fill("CNA.Transform/position/X", "1.25");
        hand.click(hand.find("the name of a property", Hand::id("CNA.Transform/position/name")), 3);
        hand.click("copy-value");
        const StudioVector3 taken = hand.ask([&] { return vectorOf(editor, "Cube", "position"); });
        hand.click(hand.find("Main Camera", Hand::text("Main Camera")));
        hand.until("the camera is selected", [&] { return selected(editor) == "Main Camera"; });
        hand.click(hand.find("the name of a property", Hand::id("CNA.Transform/position/name")), 3);
        hand.click("paste-value");
        hand.until("a copied value is pasted", [&] { return near(taken.x, 1.25f) && vectorOf(editor, "Main Camera", "position") == taken; });
        hand.press("ctrl+z");
        hand.until("as one step of undo", [&] { return !(vectorOf(editor, "Main Camera", "position") == taken); });

        // Assets: a sound that can be heard, a picture that gets lost.
        fs::copy_file(work / "HelloSprites/Assets/Textures/player.png", folder / "face.png");
        {
            constexpr std::uint32_t kRate = 8000;
            std::ofstream sound{folder / "beep.wav", std::ios::binary};
            const auto put = [&sound](std::uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) { sound.put(static_cast<char>(value >> (8 * i))); } };
            sound << "RIFF"; put(36 + 2 * kRate, 4); sound << "WAVEfmt "; put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(2 * kRate, 4); put(2, 2); put(16, 2);
            sound << "data"; put(2 * kRate, 4);
            for (std::uint32_t i = 0; i < kRate; ++i) { put(static_cast<std::uint32_t>(8000.0 * std::sin(i * 0.35)) & 0xFFFFU, 2); }
        }
        hand.click(rowOf("beep.wav"));
        const auto facts = [] {
            const auto* label = dynamic_cast<const cnaui::scene::control::Labeled*>(Hand::search(Hand::id("asset-facts")));
            return label != nullptr ? label->getText() : std::string{};
        };
        hand.until("the Inspector says what the file holds", [&] { return facts().find("8000 Hz, mono") != std::string::npos; });
        hand.click("listen");
        hand.until("a sound can be listened to", [&] { return editor.window().isListening(); });
        hand.click("listen-stop");
        hand.until("and stopped", [&] { return !editor.window().isListening(); });

        // Which scene comes first, from the menu of a scene's file.
        const auto first = [&] { return editor.session().studio().getProject().getStartupScene(); };
        const std::string began = hand.ask(first);
        fs::copy_file(fs::path{hand.ask([&] { return editor.session().studio().getScenePath(); })}, folder / "second.cnascene");
        hand.until("a scene appears among the assets", [&] { return database().findByPath("Assets/second.cnascene") != nullptr; });
        hand.click(rowOf("second.cnascene"));
        hand.move(rowOf("second.cnascene"));
        hand.button(3, true);
        hand.button(3, false);
        hand.click("asset-start");
        hand.until("the game begins with it", [&] { return first() == "Assets/second.cnascene"; });
        hand.press("ctrl+z");
        hand.until("until that is undone", [&] { return first() == began; });

        // The list is made anew while the button is down. The menu is about the file that was pointed at.
        hand.move(rowOf("face.png"));
        hand.button(3, true);
        fs::copy_file(folder / "face.png", folder / "another.png");
        hand.until("a file appears meanwhile", [&] { return database().findByPath("Assets/another.png") != nullptr; });
        hand.frames(5);
        hand.button(3, false);
        hand.click("asset-favourite");
        hand.until("an asset is made a favourite", [&] { return editor.session().shortcuts().favourites.size() == 1; });
        hand.click("asset-which");
        hand.clickText("Favourites");
        const auto listed = [&] {
            const auto* list = dynamic_cast<const cnaui::scene::control::ListView<AssetRow>*>(Hand::search(Hand::id("assets")));
            std::vector<std::string> names;
            for (int i = 0; list != nullptr && i < list->getItems().size(); ++i) { names.push_back(list->getItems().get(i).name); }
            return names;
        };
        hand.until("and is found among them", [&] { return listed() == std::vector<std::string>{"face.png"}; });
        hand.click("asset-large");
        hand.until("large pictures", [&] { return editor.window().assetPane().pictureCount() >= 1; });
        hand.shoot("favourites");
        hand.click("asset-large");
        hand.drag(rowOf("face.png"), hand.ask([&] { return onScreen(editor, {-2.0f, 0.0f, 1.0f}); }));
        hand.until("the picture is placed", [&] { return selected(editor) == "face"; });
        std::this_thread::sleep_for(std::chrono::milliseconds{700});  // Else the next click there is the second of a double click.
        const Uuid picture = hand.ask([&] { return database().findByPath("Assets/face.png")->id; });
        hand.click(rowOf("face.png"));
        hand.until("the Inspector says what uses it", [&] { return Hand::search(Hand::id("used-by/0")) != nullptr; });
        hand.shoot("asset-facts");
        fs::create_directories(folder / "Moved");
        fs::rename(folder / "face.png", folder / "Moved/face.png");
        hand.click("panel/problems");
        const auto problems = [] { return dynamic_cast<const cnaui::scene::control::ListView<std::string>*>(Hand::search(Hand::id("problems"))); };
        const auto lost = [&]() -> std::string {
            const auto* list = problems();
            for (int i = 0; list != nullptr && i < list->getItems().size(); ++i) { if (list->getItems().get(i).find("face.png") != std::string::npos) { return list->getItems().get(i); } }
            return {};
        };
        hand.until("a file that went away is a problem", [&] { return lost().find("whose file is gone") != std::string::npos; });
        const std::string line = hand.ask(lost);
        hand.click(hand.find("the problem", Hand::text(line)));
        hand.until("a click selects what needs it", [&] { return selected(editor) == "face"; });
        hand.click(hand.find("the problem", Hand::text(line)), 3);
        hand.shoot("relink");
        hand.click("relink/Assets/Moved/face.png");
        hand.until("and takes the file that was found", [&] { return lost().empty() && database().find(picture)->sourcePath == "Assets/Moved/face.png"; });

        // A panorama becomes the sky: red in front, blue at the sides and behind, bright above.
        {
            constexpr int kAcross = 128, kDown = 64;
            std::ofstream bmp{folder / "evening.bmp", std::ios::binary};
            const auto put = [&bmp](std::uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) { bmp.put(static_cast<char>(value >> (8 * i))); } };
            bmp << "BM"; put(54 + kAcross * kDown * 3, 4); put(0, 4); put(54, 4); put(40, 4); put(kAcross, 4); put(kDown, 4); put(1, 2); put(24, 2); put(0, 4); put(kAcross * kDown * 3, 4); put(2835, 4); put(2835, 4); put(0, 4); put(0, 4);
            for (int y = 0; y < kDown; ++y)
            {
                for (int x = 0; x < kAcross; ++x) { const bool front = x >= 32 && x < 96; put(y > 48 ? 0xFFFFFF : front ? 0xE04020 : 0x2040C0, 3); }
            }
        }
        const auto environment = [&]() -> const SceneEnvironment& { return editor.session().scene().getEnvironment(); };
        hand.click("panel/assets");
        hand.click("asset-which");
        hand.clickText("This folder");
        hand.click("mode-3d");
        const int before = hand.ask([&] { return editor.drawn().drawCalls; });
        hand.click(rowOf("evening.bmp"), 3);
        hand.click("asset-sky");
        hand.until("a picture becomes the sky", [&] { return environment().environmentMap.isValid() && fs::exists(folder / "evening Sky.cnaenv") && editor.drawn().drawCalls == before + 1; });
        hand.until("whose page is shown", [&] { return Hand::search(Hand::id("sky/panorama")) != nullptr; });
        hand.shoot("sky");
        hand.fill("sky/specularBaseSize", "64");
        hand.until("the Inspector writes into its file", [&] {
            EnvironmentMapDocument map;
            return loadEnvironmentMapDocument(database(), environment().environmentMap, map) == EnvironmentMapLoadProblem::None && map.settings.specularBaseSize == 64;
        });
        hand.click(hand.ask([&] { const auto view = editor.window().viewArea(); return Hand::Point{view.getMinX() + 30, view.getMinY() + 12}; }));
        hand.until("without a selection there are the scene's settings", [&] { return Hand::search(Hand::id("scene/environmentYaw")) != nullptr; });
        hand.fill("scene/environmentYaw", "90");
        hand.until("the sky is turned", [&] { return environment().environmentYaw == 90.0f; });
        hand.shoot("sky-turned");
        hand.click("scene/showSky");
        hand.until("and hidden", [&] { return !environment().showSky && editor.drawn().drawCalls == before; });

        // What the game is built for.
        hand.clickText("_Game");
        hand.click("targets");
        hand.click("target-add");
        hand.click("target-configuration");
        hand.clickText("Debug");
        hand.shoot("targets");
        hand.clickText("OK");
        hand.until("Build has another configuration", [&] {
            const Project& project = editor.session().studio().getProject();
            return project.getTargetProfiles().size() == 2 && project.getActiveTargetProfileIndex() == 1 && project.getActiveTargetProfile().configuration == StudioBuildConfiguration::Debug;
        });
        hand.press("ctrl+z");
        hand.until("which can be undone", [&] { return editor.session().studio().getProject().getTargetProfiles().size() == 1; });
    }

    /** @brief The panels go where they are dragged, and are there again the next time. */
    void layout(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const auto areaOf = [&](const std::string& node) {
            const cnaui::scene::Node* found = Hand::search(Hand::id(node));
            return found != nullptr ? found->localToScreen(found->getLayoutBounds()) : cnaui::geometry::BoundingBox(0, 0, 0, 0);
        };
        hand.until("the Inspector is on the left, where it was kept", [&] { return areaOf("inspector").getWidth() > 0 && areaOf("inspector").getMaxX() <= editor.window().viewArea().getMinX(); });

        const Hand::Point right = hand.ask([&] {
            const auto view = editor.window().viewArea();
            return Hand::Point{view.getMaxX() - 12, (view.getMinY() + view.getMaxY()) / 2};
        });
        hand.drag(hand.find("the Console's tab", Hand::id("panel/console")), right);
        hand.until("a tab dropped at an edge takes that side", [&] { return areaOf("console").getWidth() > 50 && areaOf("console").getMinX() >= editor.window().viewArea().getMaxX(); });
        hand.shoot("console-right");

        hand.drag(hand.find("the Build log's tab", Hand::id("panel/build")), hand.find("the Console", Hand::id("console")));
        hand.until("and in the middle it joins the tabs", [&] { return areaOf("build-log").getHeight() > 300 && areaOf("build-log").getMinX() >= editor.window().viewArea().getMaxX(); });

        hand.clickText("_View");
        hand.click("show/scene");
        hand.until("a panel can be hidden", [&] { return !editor.window().dock().isShown("scene") && Hand::search(Hand::id("scene-tree")) == nullptr; });
        hand.clickText("_View");
        hand.click("show/scene");
        hand.until("and shown", [&] { return Hand::search(Hand::id("scene-tree")) != nullptr; });

        hand.click("mode-code");
        hand.until("the code has an arrangement of its own", [&] { return editor.window().dock().layout() == "code" && Hand::search(Hand::id("inspector")) == nullptr; });
        hand.shoot("code");
        hand.click("mode-3d");
        hand.until("and the scene keeps its one", [&] { return editor.window().dock().layout() == "scene" && areaOf("build-log").getHeight() > 300; });
        hand.frames(3);
        hand.click(hand.ask([&] { return onScreen(editor, {0.0f, 0.5f, 0.0f}); }));
        hand.until("the picture is still pointed at", [&] { return selected(editor) == "Cube"; });

        hand.until("the arrangement is kept", [&] {
            if (!editor.window().dock().save().empty()) { return false; }
            for (const StudioNamedLayout& stored : StudioWorkspaceStore{(work / "config/cna-studio/editor-layout.json").string()}.load().named)
            {
                if (stored.name != "scene") { continue; }
                const StudioDockTree tree = StudioDockTree::fromJson(stored.layout);
                return tree.findPanel("console") == tree.findPanel("build") && tree.findPanel("console") != tree.findPanel("assets");
            }
            return false;
        });
        // A larger interface, as on a screen with small dots.
        hand.clickText("_Edit");
        hand.click("preferences");
        const std::string script = (work / "editor.sh").string();
        std::ofstream{script} << "#!/bin/sh\necho \"$@\" > '" << (work / "opened").string() << "'\n";
        fs::permissions(script, fs::perms::owner_all);
        hand.click("pref-editor");
        hand.type(script);
        hand.press("Tab");
        const double screen = hand.ask([&] { return editor.ui().getUiScale(); });
        hand.click("pref-scale");
        hand.clickText("150 %");
        hand.shoot("preferences");
        hand.clickText("OK");
        hand.until("the interface grows", [&] { return near(static_cast<float>(editor.ui().getUiScale() / screen), 1.5f); });
        hand.frames(5);
        hand.clickText("Floor");
        hand.until("the pointer still finds things", [&] { return selected(editor) == "Floor"; });
        // The panels kept their size in the larger interface and left the picture a strip.
        hand.clickText("_View");
        hand.click("reset-layout");
        hand.until("Reset Layout brings the first one back", [&] { return areaOf("inspector").getMinX() >= editor.window().viewArea().getMaxX(); });
        hand.frames(5);
        // Beside the arrow of the floor's gizmo, which stands before the cube.
        hand.click(hand.ask([&] { return onScreen(editor, {0.4f, 1.0f, -0.35f}); }));
        hand.until("in the picture too", [&] { return selected(editor) == "Cube"; });
        hand.until("and the Inspector's last button is inside the window", [&] {
            const auto button = areaOf("CNA.Transform/scale/Z"), all = areaOf("inspector");
            return button.getWidth() > 0 && button.getMaxX() <= all.getMaxX();
        });
        hand.shoot("large");
        hand.press("ctrl+shift+e");
        hand.until("the external editor starts", [&] {
            std::ifstream stream{work / "opened"};
            std::string text;
            return std::getline(stream, text) && text.find("MovingCube") != std::string::npos;
        });
        hand.until("preferences are kept", [&] { return near(StudioPreferencesStore{StudioPreferencesStore::defaultPath()}.load().preferences.uiScale, 1.5f); });

        // Build's keys for Duplicate.
        const auto cubes = [&] { return std::ranges::count_if(editor.session().scene().getEntities(), [](const StudioEntity& entity) { return entity.getName().starts_with("Cube"); }); };
        hand.clickText("_Edit");
        hand.click("shortcuts");
        hand.clickText("Duplicate   \u2013   Ctrl+D");
        hand.click("shortcut-keys");
        hand.press("ctrl+b");
        hand.shoot("shortcuts");
        hand.clickText("OK");
        hand.until("changed shortcuts are kept", [&] {
            const auto kept = StudioPreferencesStore{StudioPreferencesStore::defaultPath()}.load().preferences.editorShortcuts;
            return kept == std::map<std::string, std::string>{{"build", ""}, {"duplicate", "Ctrl+B"}};
        });
        const auto before = hand.ask(cubes);
        hand.press("ctrl+d");
        hand.frames(5);
        hand.until("the old keys do nothing", [&] { return cubes() == before; });
        hand.press("ctrl+b");
        hand.until("the new ones do what they were given to", [&] { return cubes() == before + 1 && editor.session().game().state() == GameWorkflow::State::Idle; });

        // What is wrong in the scene is listed, and leads there.
        const std::string flat = hand.ask([&] { return selected(editor); });
        hand.fill("CNA.Transform/scale/X", "0");
        hand.clickText("Sun");
        hand.until("the light is selected", [&] { return selected(editor) == "Sun"; });
        hand.click(hand.find("the panel of problems with one", [](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText().starts_with("Problems (");
        }));
        hand.click(hand.find("a scale of zero", [flat](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText().starts_with(flat + ": ");
        }));
        hand.until("a click on the problem selects the entity", [&] { return selected(editor) == flat; });
        hand.shoot("problems");

        // An arrangement that is kept, spoilt and recalled.
        hand.clickText("_View");
        hand.click("layouts");
        hand.click("layout-keep");
        hand.type("Mine");
        hand.clickText("OK");
        hand.until("the layout is kept", [&] { return editor.window().dock().kept() == std::vector<std::string>{"Mine"}; });
        hand.clickText("_View");
        hand.click("show/inspector");
        hand.until("a panel is hidden", [&] { return !editor.window().dock().isShown("inspector"); });
        hand.clickText("_View");
        hand.click("layouts");
        hand.click("layout/Mine");
        hand.until("and comes back with the kept layout", [&] { return editor.window().dock().isShown("inspector"); });

        // A panel over the others.
        hand.click(hand.find("the Console's tab", Hand::id("panel/console")), 3);
        hand.click("float-panel");
        hand.until("a panel floats", [&] { return editor.window().dock().isFloating("console") && areaOf("floating/console").getWidth() > 300; });
        hand.frames(3);
        const auto before_ = hand.ask([&] { return areaOf("floating/console"); });
        const auto title = hand.find("its title", Hand::id("panel/console"));
        hand.drag(title, {title.first - 150, title.second + 60});
        hand.until("it is moved by its title", [&] {
            const auto now = areaOf("floating/console");
            return std::abs(now.getMinX() - before_.getMinX() + 150) < 12 && std::abs(now.getMinY() - before_.getMinY() - 60) < 12;
        });
        const auto corner = hand.find("its corner", Hand::id("size/console"));
        hand.drag(corner, {corner.first + 90, corner.second + 40});
        hand.until("and sized by its corner", [&] { return std::abs(areaOf("floating/console").getWidth() - before_.getWidth() - 90) < 12; });
        hand.shoot("floating");
        hand.click("dock/console");
        hand.until("and docks again", [&] { return editor.window().dock().isShown("console") && !editor.window().dock().isFloating("console"); });

        hand.clickText("_Edit");
        hand.click("preferences");
        hand.click("pref-theme");
        hand.clickText("Light");
        hand.click("pref-scale");
        hand.clickText("100 %");
        hand.clickText("OK");
        hand.until("the interface is smaller again", [&] { return near(static_cast<float>(editor.ui().getUiScale() / screen), 1.0f); });
        hand.frames(5);
        hand.shoot("light");
        hand.until("and light", [&] {
            const StudioDecodedImage image = studioDecodeImageFile((work / "light.png").string()).image;
            return !image.isEmpty() && image.pixels[(4 * (image.width - 40)) + 1] > 200;
        });
        hand.click("mode-code");
        hand.frames(10);
        hand.shoot("light-code");
    }

    /** @brief Milestone 5: a level of tiles is painted with the pointer. */
    void tiles(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        // The picture is cut into four.
        fs::copy_file(work / "HelloSprites/Assets/Textures/player.png", work / "HelloSprites/Assets/sheet.png");
        hand.until("a 2D project opens", [&] { return editor.session().openProject((work / "HelloSprites" / "HelloSprites.cnaproject").string()) && named(editor, "Player") != nullptr; });
        const Hand::Test row = [](const cnaui::scene::Node& node) {
            const auto* cell = dynamic_cast<const cnaui::scene::control::ListCell<AssetRow>*>(&node);
            return cell != nullptr && !cell->isEmpty() && cell->getItem().name == "sheet.png";
        };
        hand.clickText("E_ntity");
        hand.click("create/empty");
        hand.click("add-component");
        hand.clickText("Rendering");
        hand.clickText("Tilemap");
        hand.until("a tilemap is added", [&] { return selected(editor) == "Entity" && named(editor, "Entity")->findComponent(BuiltinComponentIds::kTilemap) != nullptr; });
        for (const auto& [field, value] : {std::pair{"tileWidth", "16"}, std::pair{"tileHeight", "16"}, std::pair{"sheetColumns", "2"}, std::pair{"columns", "8"}, std::pair{"rows", "6"}})
        {
            hand.fill(std::string{"CNA.Tilemap/"} + field, value);
        }
        hand.clickText("Assets");
        hand.drag(hand.find("sheet.png", row), hand.find("CNA.Tilemap/tileSet", Hand::id("CNA.Tilemap/tileSet")));
        hand.click("tile-palette");  // Its middle is the corner of the last tile.
        hand.until("a tile taken from the sheet turns to painting", [&] { return editor.view().tool() == Tool::Tiles && editor.view().tile == 3; });
        const auto cell = [&](int x, int y) {
            return hand.ask([&] {
                const StudioVector3 origin = vectorOf(editor, "Entity", "position");
                return onScreen(editor, {origin.x + (static_cast<float>(x) + 0.5f) * 16.0f, origin.y + (static_cast<float>(y) + 0.5f) * 16.0f, 0.0f});
            });
        };
        const auto painted = [&] {
            std::size_t count = 0;
            const TilemapGrid grid = readTilemapGrid(*named(editor, "Entity")->findComponent(BuiltinComponentIds::kTilemap), editor.session().studio().getComponentRegistry().find(BuiltinComponentIds::kTilemap));
            for (int y = 0; y < grid.rows; ++y) { for (int x = 0; x < grid.columns; ++x) { count += grid.at(x, y) == 3 ? 1 : 0; } }
            return count;
        };
        const std::size_t sprites = hand.ask([&] { return static_cast<std::size_t>(editor.drawn().sprites); });
        hand.drag(cell(0, 0), cell(7, 0));
        hand.until("a stroke paints a row, which is drawn", [&] { return painted() == 8 && static_cast<std::size_t>(editor.drawn().sprites) == sprites + 8; });
        hand.hold(XK_Shift_L, true);
        hand.drag(cell(2, 2), cell(4, 4));
        hand.hold(XK_Shift_L, false);
        hand.until("Shift fills a rectangle", [&] { return painted() == 17; });
        hand.frames(3);
        hand.shoot("tiles");
        hand.press("ctrl+z");
        hand.until("which is one step", [&] { return painted() == 8; });
    }

    /** @brief Milestone 3: a 2D game from nothing. A picture becomes a sprite, the sprite walks by keyboard, the game runs alone. */
    /** @brief What the panel of the scenario `plugins` was told; the editor's thread writes it. */
    struct PanelState
    {
        int pressed = 0, drawn = 0;
        bool on = false;
        PropertyValue speed{1.5f}, way{std::string{"slow"}};
        std::string note;
        bool noted = false, chosen = false, open = false;
    };
    PanelState panel;

    void addTestPanel(StudioContext& studio)
    {
        PluginPanel made;
        made.ownerId = "test";
        made.title = "Everything";
        made.preferredSide = DockSide::Left;
        made.draw = [](StudioUi& ui, StudioContext&) {
            ++panel.drawn;
            ui.text("Pressed " + std::to_string(panel.pressed) + " times");
            if (ui.button("Press")) { ++panel.pressed; }
            ui.sameLine();
            (void)ui.checkbox("On", panel.on);
            ui.separator();
            (void)ui.propertyField("Speed", panel.speed);
            const UiTextFieldResult typed = ui.inputText("note", panel.note);
            panel.noted = panel.noted || typed.committed;
            const UiTreeNodeResult node = ui.treeNode(std::string{"root"}, "Root", panel.chosen, false);
            panel.open = node.expanded;
            if (node.clicked) { panel.chosen = true; }
            if (node.expanded)
            {
                (void)ui.treeNode(std::string{"leaf"}, "Leaf", false, true);
                ui.treePop();
            }
            if (panel.pressed == 3) { throw std::runtime_error{"three is too many"}; }
        };
        studio.getPluginExtensions().addPanel(std::move(made));
    }

    void plugins(Hand& hand, const fs::path&)
    {
        EditorGame& editor = hand.editor();
        const auto said = [&](const std::string& what) {
            return std::ranges::any_of(editor.session().log().entries(), [&](const StudioLogEntry& entry) { return entry.message.find(what) != std::string::npos; });
        };
        // From the library of the test plugin.
        hand.clickText("Tools");
        hand.clickText("Test Plugin Command");
        hand.until("a plugin's command runs from the menu it names", [&] { return said("Test plugin command ran."); });
        hand.clickText("Test Plugin Panel");
        (void)hand.find("what the plugin's panel says", [](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText() == "Drawn by the test plugin.";
        });
        hand.clickText("Inspector");
        hand.clickText("Cube");
        hand.click("add-component");
        hand.clickText("Test");
        hand.clickText("Plugin Component");
        hand.until("a plugin's component is added like Studio's own", [&] { return named(editor, "Cube")->findComponent("Test.PluginComponent") != nullptr; });

        // Every kind of node a panel can have.
        hand.clickText("Everything");
        hand.clickText("Press");
        hand.until("a button is pressed once", [] { return panel.pressed == 1; });
        (void)hand.find("the new text", [](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText() == "Pressed 1 times";
        });
        hand.clickText("On");
        hand.until("a box is checked", [] { return panel.on; });
        const auto field = [&](const std::string& now) {
            return hand.find("a field with '" + now + "'", [now](const cnaui::scene::Node& node) {
                const auto* text = dynamic_cast<const cnaui::scene::control::TextField*>(&node);
                if (text == nullptr || text->getText() != now) { return false; }
                for (const cnaui::scene::Parent* above = text->getParent(); above != nullptr; above = above->getParent()) { if (above->getId() == "plugin-panel") { return true; } }
                return false;
            });
        };
        hand.click(field("1.5"));
        hand.press("ctrl+a");
        hand.type("2.25");
        hand.press("Return");
        hand.until("a number is taken over", [] { return near(panel.speed.get<float>(), 2.25f); });
        hand.press("ctrl+a");
        hand.type("fast");
        hand.press("Return");
        (void)field("2.25");
        hand.until("and what is no number is not", [] { return near(panel.speed.get<float>(), 2.25f); });
        hand.click(field(""));
        hand.type("hello");
        hand.until("a text is heard while it is typed", [] { return panel.note == "hello" && !panel.noted; });
        hand.press("Return");
        hand.until("and when it is finished", [] { return panel.noted; });
        hand.clickText("\u25b8 Root");
        hand.until("a branch is chosen by its name", [] { return panel.chosen && !panel.open; });
        const auto root = hand.find("Root", [](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText() == "\u25b8 Root";
        });
        const double left = hand.ask([&] {
            const cnaui::scene::Node* node = hand.search([](const cnaui::scene::Node& candidate) {
                const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&candidate);
                return labeled != nullptr && labeled->getText() == "\u25b8 Root";
            });
            return node->localToScreen(node->getLayoutBounds()).getMinX();
        });
        hand.click(Hand::Point{left + 5, root.second});
        hand.until("and opened by its arrow", [] { return panel.open; });
        hand.shoot("panel");
        hand.clickText("Press");
        hand.clickText("Press");
        hand.until("a panel that fails is told of", [&] { return said("three is too many"); });
        const int drawn = hand.ask([] { return panel.drawn; });
        hand.frames(30);
        hand.until("and is not asked again", [&] { return panel.drawn == drawn; });
    }

    /** @brief A project of Studio 1.0: it plays without being built, and can become a game with code. */
    /** @brief examples/Ember: a button and a label made in the picture, and the game's menu used by keyboard and mouse. */
    void menus(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        // Without what somebody built there: it is large, and it is not the example.
        fs::create_directories(work / "Ember");
        for (const fs::directory_entry& entry : fs::directory_iterator{fs::path{CNA_STUDIO_SOURCE_ROOT} / "examples/Ember"})
        {
            if (entry.path().filename() != "build") { fs::copy(entry.path(), work / "Ember" / entry.path().filename(), fs::copy_options::recursive); }
        }
        (void)hand.ask([&] { return editor.session().openProject((work / "Ember/Ember.cnaproject").string()); });
        hand.until("the example is open", [&] { return editor.session().scene().getName() == "Menu" && editor.view().mode() == ViewMode::TwoD && editor.view().size().x > 300.0f; });
        hand.shoot("ember");
        // The wall is dark all over; beside its tiles in the sheet lie a bright plank and brighter spikes.
        hand.press("F12");
        const fs::path captured = work / "Ember/Captures/Menu-1.png";
        hand.until("a picture of the view is saved", [&] { return !studioDecodeImageFile(captured.string()).image.isEmpty(); });
        {
            const StudioDecodedImage image = studioDecodeImageFile(captured.string()).image;
            const auto bright = [&](std::size_t x, std::size_t y) { const std::size_t at = (y * image.width + x) * 4; return image.pixels[at] + image.pixels[at + 1] + image.pixels[at + 2]; };
            int hairs = 0;
            for (std::size_t y = image.height / 10; y < image.height * 4 / 10; ++y)
            {
                for (std::size_t x = image.width * 7 / 10; x + 1 < image.width * 9 / 10; ++x) { if (bright(x, y) > bright(x - 1, y) + 60 && bright(x, y) > bright(x + 1, y) + 60) { ++hairs; } }
            }
            hand.until("no tile shows a hair of the one beside it in the sheet", [&] { return hairs == 0; });
        }

        (void)hand.ask([&] { editor.session().select({named(editor, "Main")->getId()}); return 0; });
        const auto made = [&](const std::string& what) { hand.clickText("E_ntity"); hand.click("create-interface"); hand.click("create/" + what); };
        made("ui.button");
        hand.until("a button is made inside the panel that was selected", [&] {
            const StudioEntity* button = named(editor, selected(editor));
            return button != nullptr && button->findComponent("CNA.UiButton") != nullptr && button->getParentId() == named(editor, "Main")->getId();
        });
        hand.press("ctrl+z");
        hand.until("one step takes it back", [&] { return editor.session().scene().getEntityCount() == 24; });

        (void)hand.ask([&] { editor.session().select({}); return 0; });
        made("ui.label");
        hand.until("a label stands on the window", [&] { const StudioEntity* label = named(editor, selected(editor)); return label != nullptr && label->findComponent("CNA.UiElement") != nullptr; });
        const std::string label = hand.ask([&] { return selected(editor); });
        const StudioVector3 before = hand.ask([&] { return vectorOf(editor, label, "position"); });
        const auto place = [&](float right, float down) {
            return hand.ask([&] {
                const float unit = editor.view().size().y / CNA::Gameplay::OnScreen::kScreenHeight;
                const auto area = editor.window().viewArea();
                return Hand::Point{area.getMinX() + area.getWidth() / 2 + right * unit, area.getMinY() + area.getHeight() / 2 + down * unit};
            });
        };
        hand.click("mode-2d");
        // By its left part: the panel lies over the right one, and a click there means the panel.
        hand.drag(place(before.x - 80.0f, before.y), place(before.x - 280.0f, before.y + 200.0f));
        hand.until("the mouse moves it", [&] { const StudioVector3 now = vectorOf(editor, label, "position"); return near(now.x, before.x - 200.0f, 12.0f) && near(now.y, before.y + 200.0f, 12.0f); });
        hand.shoot("label");
        hand.press("ctrl+s");
        hand.until("all is saved", [&] { return !editor.session().isModified(); });

        GameWorkflow& game = editor.session().game();
        const fs::path saves = work / "saves";
        (void)hand.ask([&] { game.setGameArguments({"--save-directory=" + saves.string()}); return 0; });
        hand.click("play");
        hand.until("the game runs", [&] { return game.state() == GameWorkflow::State::Playing; }, 300);
        hand.until("and reports its frames", [&] { return game.frameStats()["framesPerSecond"].asNumber() > 0.0; }, 30);
        hand.focus(hand.otherWindow());
        const auto wait = [] { std::this_thread::sleep_for(std::chrono::milliseconds{250}); };
        const auto key = [&](KeySym which) { hand.hold(which, true); std::this_thread::sleep_for(std::chrono::milliseconds{120}); hand.hold(which, false); wait(); };
        for (const KeySym which : {XK_Down, XK_Return, XK_Left, XK_Down, XK_Down, XK_Down, XK_a, XK_d, XK_a, XK_Down, XK_Return}) { key(which); }
        hand.until("the keyboard goes through the menu, and a name is typed", [&] {
            const JsonParseResult kept = Json::parse(read(saves / "settings.json"));
            return kept.succeeded && kept.value["values"]["player"].asString() == "ada" && std::abs(kept.value["values"]["volume.Music"].asNumber() - 0.7) < 0.01;
        });
        const auto scene = [&] { for (const StudioLogEntry& entry : editor.session().log().entries()) { if (entry.message.find("loaded scene 'Level1'") != std::string::npos) { return true; } } return false; };
        for (const KeySym which : {XK_Up, XK_Return}) { key(which); }
        hand.until("a new game begins", scene);
        hand.focusWindow();
        hand.click("stop");
        hand.until("Stop ends it", [&] { return game.state() == GameWorkflow::State::Idle && !game.player().isRunning(); });
        hand.until("and the menu is as it was", [&] { return editor.session().scene().getName() == "Menu" && !editor.session().isModified(); });
    }

    void oldProject(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        GameWorkflow& game = editor.session().game();
        const auto state = [&] { return game.state(); };
        // A renderer this CNA has not got, as 1.0's template for an empty 3D world names.
        (void)hand.ask([&] { editor.session().studio().getProject().setDefaultGraphicsBackend("OPENGL33"); return 0; });
        hand.click("play");
        hand.until("an old project plays at once", [&] { return state() == GameWorkflow::State::Playing; }, 20);
        hand.until("and reports its frames", [&] { return game.frameStats()["framesPerSecond"].asNumber() > 0.0; }, 60);
        const auto picture = [&](const std::string& name) {
            hand.focusWindow();
            hand.clickText("_File");
            hand.click("save-picture");
            const fs::path path = work / "HelloSprites/Captures" / name;
            hand.until("a picture of the game: " + name, [&] { return !studioDecodeImageFile(path.string()).image.isEmpty(); });
            return studioDecodeImageFile(path.string()).image;
        };
        const auto before = picture("Level01-1.png");
        hand.until("it shows more than its background", [&] { return countDistinctColors(before.pixels.data(), before.pixels.size() / 4, 64) > 3; });
        hand.click("pause");
        hand.until("it pauses", [&] { return state() == GameWorkflow::State::Paused; });
        hand.click("stop");
        hand.until("Stop ends it", [&] { return state() == GameWorkflow::State::Idle && !game.player().isRunning(); });

        hand.clickText("_Game");
        hand.click("adopt");
        hand.shoot("adopt");
        hand.clickText("Make It a Game");
        hand.until("it is a game with behaviours now", [&] { return game.isAvailable() && editor.session().scene().getName() == "Level01"; });
        hand.until("with what builds it", [&] { return fs::exists(work / "HelloSprites/CMakeLists.txt"); });
    }

    void sprites(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        hand.click("start-new");
        hand.click("project-template");
        hand.clickText("2D Game");
        hand.click("project-place");
        hand.press("ctrl+a");
        hand.type(work.string());
        hand.click("project-name");
        hand.press("ctrl+a");
        hand.type("Glider");
        hand.clickText("Create");
        hand.until("the dialog creates a 2D project", [&] {
            return editor.session().studio().hasProject() && editor.session().scene().getCoordinates() == SceneCoordinates::YDown && editor.view().mode() == ViewMode::TwoD && editor.view().size().x > 300.0f;
        });

        fs::copy_file(fs::path{CNA_STUDIO_SOURCE_ROOT} / "examples/HelloSprites/Assets/Textures/player.png", work / "Glider/Assets/ship.png");
        const Hand::Test row = [](const cnaui::scene::Node& node) {
            const auto* cell = dynamic_cast<const cnaui::scene::control::ListCell<AssetRow>*>(&node);
            return cell != nullptr && !cell->isEmpty() && cell->getItem().name == "ship.png";
        };
        hand.drag(hand.find("ship.png", row), hand.ask([&] { return onScreen(editor, {300.0f, 200.0f, 0.0f}); }));
        hand.until("the picture is a sprite where it was dropped", [&] {
            const StudioVector3 at = vectorOf(editor, "ship", "position");
            return selected(editor) == "ship" && near(at.x, 300.0f, 2.0f) && near(at.y, 200.0f, 2.0f) && editor.drawn().sprites == 1;
        });
        const StudioVector3 start = hand.ask([&] { return vectorOf(editor, "ship", "position"); });

        hand.click("add-component");
        hand.clickText("New C++ Behaviour\u2026");
        hand.click("behaviour-name");
        hand.press("ctrl+a");
        hand.type("Glide");
        hand.press("Return");
        hand.until("a behaviour is written and attached", [&] { return named(editor, "ship")->findComponent("Glider.Glide") != nullptr && editor.window().isCodeShown(); });
        hand.click("mode-2d");

        // A score: on the window whatever the camera does, in two lines, written by the game.
        hand.clickText("E_ntity");
        hand.click("create/text.screen");
        const auto words = [&] { return named(editor, "Text on Screen")->findComponent("CNA.Text")->getProperty("text").get<std::string>(); };
        hand.until("a text is made, with a font", [&] { return selected(editor) == "Text on Screen" && editor.drawn().sprites == 2 && fs::exists(work / "Glider/Assets/Fonts/IBMPlexSans-Regular.ttf"); });
        const auto typed = [] { const auto* area = dynamic_cast<const cnaui::scene::control::TextArea*>(Hand::search(Hand::id("CNA.Text/text"))); return area != nullptr ? area->getText() : std::string{}; };
        hand.click("CNA.Text/text");
        hand.type("s");
        hand.until("a click puts the caret behind the text", [&] { return typed() == "Texts"; });
        hand.press("ctrl+a");
        hand.type("Flown");
        hand.press("Return");
        hand.type("nothing");
        hand.shoot("text");
        hand.fill("CNA.Transform/position/X", "20");
        hand.until("the Inspector takes a text of two lines", [&] { return words() == "Flown\nnothing"; });
        hand.click(hand.find("ship", Hand::text("ship")));
        hand.until("the ship is selected", [&] { return selected(editor) == "ship"; });
        const Hand::Point score = hand.ask([&] {
            const float unit = editor.view().size().y / CNA::Gameplay::OnScreen::kScreenHeight;
            const auto area = editor.window().viewArea();
            return Hand::Point{area.getMinX() + 40.0f * unit, area.getMinY() + 36.0f * unit};
        });
        hand.click(score);
        hand.until("a click on the text selects it", [&] { return selected(editor) == "Text on Screen"; });
        {
            const fs::path source = work / "Glider/Source/Glide.cpp";
            std::string code = read(source);
            const std::string moves = "transform().translate(direction * (speed * elapsed));\n";
            code.replace(code.find(moves), moves.size(), moves + "    if (Entity* score = world().find(\"Text on Screen\")) { score->get<Text>()->text = \"Flown\\n\" + std::to_string(static_cast<int>(transform().position.x - 300.0f)); }\n");
            code.replace(code.find("#include \"CNA/Gameplay/Input.hpp\"\n"), 0, "#include \"CNA/Gameplay/Components.hpp\"\n#include \"CNA/Gameplay/World.hpp\"\n");
            std::ofstream{source} << code;
        }
        hand.press("ctrl+s");
        hand.until("all is saved", [&] { return !editor.session().isModified(); });

        const auto state = [&] { return editor.session().game().state(); };
        const fs::path world = work / "world.json";
        (void)hand.ask([&] { editor.session().game().setGameArguments({"--dump-world=" + world.string()}); return 0; });
        hand.click("play");
        hand.until("the game runs", [&] { return state() == GameWorkflow::State::Playing; }, 300);
        hand.until("and reports its frames", [&] { return editor.session().game().frameStats()["framesPerSecond"].asNumber() > 0.0; }, 30);

        // Where its time goes.
        const auto& profiler = editor.window().profilerPane();
        hand.focusWindow();
        hand.clickText("Profiler");
        hand.until("the Profiler names the behaviour and how often it is called", [&] { return profiler.rows().size() == 1 && profiler.rows()[0].type == "Glider.Glide" && profiler.rows()[0].calls > 1.9 && profiler.rows()[0].calls < 12.0; });
        hand.until("and counts frames", [&] { return profiler.status().find("frames per second") != std::string::npos && editor.session().game().profile().frames().size() > 300; });
        const auto graph = hand.find("the graph", Hand::id("profiler-graph"));
        hand.click("profiler-hold");
        hand.move(graph);
        hand.until("a frame under the pointer tells its parts", [&] { return profiler.status().find("Drawing") != std::string::npos; });
        hand.shoot("profiler");
        hand.click("profiler-hold");
        const auto cost = hand.find("the behaviour's row", Hand::text("Glider.Glide"));
        hand.click(cost);
        hand.click(cost);
        hand.until("a double click opens its source", [&] { const auto* file = editor.window().code().active(); return file != nullptr && file->path.ends_with("Glide.cpp"); });
        hand.clickText("2D");
        hand.clickText("Assets");
        hand.focus(hand.otherWindow());
        hand.hold(XK_d, true);
        hand.hold(XK_s, true);
        std::this_thread::sleep_for(std::chrono::milliseconds{600});
        hand.hold(XK_d, false);
        hand.hold(XK_s, false);
        hand.frames(3);
        hand.focusWindow();
        hand.clickText("_File");
        hand.click("save-picture");
        hand.until("a picture of the running game is saved", [&] { return !studioDecodeImageFile((work / "Glider/Captures/Main-1.png").string()).image.isEmpty(); });
        hand.click("stop");
        hand.until("Stop ends it", [&] { return state() == GameWorkflow::State::Idle && !editor.session().game().player().isRunning(); });
        const auto went = [&](const fs::path& dump) {
            const JsonParseResult parsed = Json::parse(read(dump));
            for (const JsonValue& entity : parsed.value["entities"].getElements())
            {
                if (entity["name"].asString() != "ship") { continue; }
                const auto& at = entity["position"].getElements();
                return StudioVector3{static_cast<float>(at.at(0).asNumber()) - start.x, static_cast<float>(at.at(1).asNumber()) - start.y, 0.0f};
            }
            return StudioVector3{};
        };
        const StudioVector3 played = went(world);
        std::cout << "played: " << played.x << ", " << played.y << std::endl;
        hand.until("D and S move the sprite right and down", [&] { return played.x > 50.0f && played.y > 50.0f; });
        hand.until("and the scene is as it was", [&] { return near(vectorOf(editor, "ship", "position").x, start.x) && !editor.session().isModified(); });

        // What the view shows, without its lines.
        hand.press("F12");
        hand.until("F12 saves the picture of the view", [&] { return fs::exists(work / "Glider/Captures/Main-2.png"); });
        const auto points = [](const fs::path& path) {
            const StudioDecodedImage image = studioDecodeImageFile(path.string()).image;
            return image.isEmpty() ? std::size_t{0} : countDistinctColors(image.pixels.data(), image.pixels.size() / 4, 64);
        };
        hand.until("with the sprite in it", [&] { return points(work / "Glider/Captures/Main-2.png") > 3; });

        hand.clickText("_Help");
        hand.click("diagnostics");
        (void)hand.find("a report that names the renderer", [](const cnaui::scene::Node& node) {
            const auto* text = dynamic_cast<const cnaui::scene::control::TextArea*>(&node);
            return text != nullptr && text->getText().find("Renderer: OPENGLES3") != std::string::npos;
        });
        hand.shoot("diagnostics");
        hand.clickText("Close");

        hand.clickText("_Game");
        hand.click("compare-renderers");
        (void)hand.find("the comparison", [](const cnaui::scene::Node& node) { return node.getId() == "comparison"; });
        hand.until("both renderers left a picture", [&] {
            const auto& entries = editor.window().comparison().entries();
            return entries.size() == 2 && entries[0].problem.empty() && entries[1].problem.empty() && entries[1].difference.comparable;
        });
        const double differs = hand.ask([&] { return editor.window().comparison().entries()[1].difference.getDifferingFraction(); });
        std::cout << "renderers differ in " << differs * 100.0 << " %" << std::endl;
        hand.until("of much the same thing", [&] { return differs < 0.02; });
        hand.shoot("renderers");
        hand.focusWindow();  // The compared games had the keyboard, and nobody here gives it back.
        hand.clickText("Close");
        hand.shoot("sprite");

        // The same game without the editor: a second to the right, at 60 steps.
        const std::string game = hand.ask([&] { return editor.session().studio().getLanguage()->builtGame(editor.session().studio().getProject()).executable; });
        std::ofstream{work / "keys.txt"} << "10 +D\n70 -D\n";
        const fs::path alone = work / "alone.json", picture = work / "alone.png";
        const std::string command = "\"" + game + "\" --lockstep --frames=90 --graphics=OPENGLES3 \"--screenshot=" + picture.string() + "\" \"--input-script=" + (work / "keys.txt").string() + "\" \"--dump-world=" + alone.string() + "\"";
        const int code = std::system(command.c_str());
        const StudioVector3 moved = went(alone);
        std::cout << "alone: " << moved.x << ", " << moved.y << std::endl;
        hand.focusWindow();  // The game's window had the keyboard, and here is no window manager to give it back.
        // The finished game: made from the menu, run from where it was written.
        const fs::path dist = work / "Glider/dist";
        const auto make = [&](const char* what, const char* item = "package") {
            hand.clickText("_Game");
            hand.click(item);
            hand.until(what, [&] { return state() == GameWorkflow::State::Building; });
            hand.until("and it is made", [&] { return state() == GameWorkflow::State::Idle && editor.session().game().lastBuildSucceeded() == true; }, 300);
        };
        // What a build runs is what the commands say, by the same plan.
        hand.until("a build uses as many jobs as the preferences say", [&] {
            StudioPreferences preferences = editor.session().preferences();
            preferences.buildJobs = 2;
            (void)editor.session().setPreferences(preferences);
            return editor.session().game().buildCommands().find("--parallel 2\n") != std::string::npos;
        });
        make("Make Finished Game builds");
        const fs::path elsewhere = work / "shipped";
        fs::copy(dist, elsewhere, fs::copy_options::recursive);
        const fs::path away = work / "away.json";
        const int shipped = std::system(("cd / && env -u CNA_GAMEPLAY_SDK \"" + (elsewhere / fs::path{game}.filename()).string() + "\" --headless --lockstep --frames=90 \"--input-script=" + (work / "keys.txt").string() + "\" \"--dump-world=" + away.string() + "\"").c_str());
        const StudioVector3 sailed = went(away);
        hand.until("copied away from the project it runs the same", [&] { return shipped == 0 && near(sailed.x, 200.0f, 0.1f); });

        // What is gone from the project goes from there too; what the user put there stays.
        std::ofstream{dist / "notes.txt"} << "mine";
        fs::copy_file(work / "Glider/Assets/ship.png", work / "Glider/Assets/spare.png");
        make("again with one more picture");
        const bool there = fs::exists(dist / "Assets/spare.png");
        fs::remove(work / "Glider/Assets/spare.png");
        make("and once more without it");
        hand.until("the picture came and went, the note stayed", [&] { return there && !fs::exists(dist / "Assets/spare.png") && fs::exists(dist / "Assets/ship.png") && fs::exists(dist / "notes.txt"); });

        // The same menu for other systems, where there is what it takes.
        const std::string sdk = findGameplaySdk();
        if (!findGameplayWebSdk(sdk).empty() && !findEmscriptenToolchain().empty())
        {
            make("Make Web Page builds", "package-web");
            hand.until("a page", [&] { return fs::exists(work / "Glider/dist-web/index.html"); });
        }
        if (!findGameplayWindowsSdk(sdk).empty() && !findWindowsCompiler().empty())
        {
            make("Make Game for Windows builds", "package-windows");
            hand.until("a program for Windows", [&] { return fs::exists(work / "Glider/dist-windows" / (fs::path{game}.filename().string() + ".exe")); });
        }

        hand.until("the game alone does the same", [&] { return code == 0 && near(moved.x, 200.0f, 0.1f) && near(moved.y, 0.0f, 0.1f) && fs::exists(picture); });

    }

    /** @brief Studio ended with unsaved work: the start page leads back to it. */
    void recovery(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        hand.shoot("start");
        hand.click("recent/MovingCube");
        hand.until("the project opens", [&] { return named(editor, "Cube") != nullptr; });
        (void)hand.find("the question", Hand::text("Recover unsaved work?"));
        hand.shoot("question");
        hand.press("Return");
        hand.until("the unsaved entity is back", [&] { return named(editor, "Forgotten") != nullptr && editor.session().isModified(); });
        hand.press("ctrl+s");
        hand.until("and is saved", [&] { return !editor.session().isModified() && !editor.session().recovery().hasRecoverable(); });
        hand.shoot("recovered");

        // A scene that was cut short is refused with a reason, and what is open stays.
        const fs::path broken = work / "MovingCube/Scenes/Broken.cnascene", good = work / "MovingCube/Scenes/Main.cnascene";
        const std::string whole = read(good);
        std::ofstream{broken, std::ios::binary} << whole.substr(0, whole.size() / 2);
        const bool opened = hand.ask([&] { return editor.session().openScene(broken.string()); });
        hand.until("a damaged scene is refused and the open one stays", [&] {
            return !opened && named(editor, "Forgotten") != nullptr && editor.session().studio().getScenePath() == good.string()
                && editor.session().log().entries().back().message.find("Cannot open") != std::string::npos;
        });
    }

    /** @brief Milestone 2, by hand: a project from the dialog, a behaviour, Play, a live edit, Stop. */
    void behaviour(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        hand.click("start-new");
        hand.click("project-place");
        hand.press("ctrl+a");
        hand.type(work.string());
        hand.click("project-name");
        hand.press("ctrl+a");
        hand.type("Walker");
        hand.shoot("new-project");
        hand.clickText("Create");
        hand.until("the dialog creates a project", [&] { return editor.session().studio().hasProject() && editor.session().studio().getProject().getName() == "Walker"; });
        hand.until("which is shown", [&] { return named(editor, "Main Camera") != nullptr && editor.view().size().x > 300.0f; });

        hand.click("create");
        hand.clickText("Cube");
        hand.until("the cube is selected", [&] { return selected(editor) == "Cube"; });
        hand.click("add-component");
        hand.clickText("New C++ Behaviour\u2026");
        hand.click("behaviour-name");
        hand.press("ctrl+a");
        hand.type("Walk");
        hand.press("Return");
        hand.until("a behaviour is written and attached", [&] {
            return fs::exists(work / "Walker" / "Source" / "Walk.cpp") && named(editor, "Cube")->findComponent("Walker.Walk") != nullptr;
        });
        hand.shoot("behaviour");

        const fs::path source = work / "Walker" / "Source" / "Walk.cpp";
        const auto state = [&] { return editor.session().game().state(); };
        const auto file = [&] { return editor.window().code().active(); };
        const auto line = [&] { return file()->text.line(file()->cursor.caret().line); };
        hand.until("its code is shown", [&] { return editor.window().isCodeShown() && file() != nullptr && file()->name == "Source/Walk.cpp" && file()->text.lineCount() > 10; });

        // Wrong code first: the editor says where, and leads there.
        hand.press("ctrl+f");
        hand.type("transform");
        hand.press("Return");
        hand.until("the text is found", [&] { return file()->cursor.selectedText() == "transform"; });
        hand.press("Escape");
        hand.press("End");
        hand.press("Return");
        hand.type("sped = 1.0f; // \"wrong\"");
        hand.until("a line is written below, as deep", [&] { return line() == "    sped = 1.0f; // \"wrong\""; });
        const std::size_t wrong = hand.ask([&] { return file()->cursor.caret().line; });
        hand.click("play");
        hand.until("Play saves it and builds", [&] { return state() == GameWorkflow::State::Building && read(source).find("sped") != std::string::npos; });
        hand.shoot("building");
        hand.until("wrong code ends the build", [&] { return state() == GameWorkflow::State::Idle; }, 300);
        hand.press("ctrl+Home");
        hand.click(hand.find("the error with its file", [](const cnaui::scene::Node& node) {
            const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
            return labeled != nullptr && labeled->getText().starts_with("Source/Walk.cpp:") && labeled->getText().find("sped") != std::string::npos;
        }));
        hand.until("a click on the error goes there", [&] { return file()->cursor.caret() == TextPosition{wrong, 4}; });
        hand.until("clangd marks it too", [&] { return !file()->problems.empty() && file()->problems.front().range.start.line == wrong; }, 60);
        hand.shoot("compile-error");
        hand.press("ctrl+x");
        hand.until("the line is cut", [&] { return file()->text.bytes().find("sped") == std::string::npos; });

        // Completion and definitions.
        hand.press("Up");
        hand.press("End");
        hand.press("Return");
        hand.type("transform().transl");
        (void)hand.find("completions", Hand::id("completions"));
        hand.shoot("completion");
        hand.press("Return");
        hand.until("Enter takes the suggestion", [&] { return line().starts_with("    transform().translate"); });
        hand.press("ctrl+x");
        hand.press("Up");
        hand.press("Home");
        hand.press("ctrl+Right");
        hand.press("ctrl+Right");
        hand.press("F12");
        hand.until("F12 opens the definition, read only", [&] { return file()->readOnly && file()->name != "Walk.cpp" && line().find("translate") != std::string::npos; }, 30);
        hand.shoot("definition");
        hand.press("alt+Left");
        hand.until("and Alt+Left comes back", [&] { return file()->name == "Source/Walk.cpp"; });
        hand.until("the text is as it was", [&] { return file()->text.bytes().find("transl") == file()->text.bytes().find("translate(direction") && file()->problems.empty(); }, 30);
        const std::string good = hand.ask([&] { return file()->text.bytes(); });
        const auto write = [&](const std::string& text) { std::ofstream{source, std::ios::binary} << text; };
        const auto with = [&](const std::string& extra) { std::string text = good; return text.insert(text.find("    const Vector3 direction"), extra); };
        hand.click("mode-3d");

        const fs::path world = work / "world.json";
        (void)hand.ask([&] { editor.session().game().setGameArguments({"--dump-world=" + world.string()}); return 0; });
        hand.click("play");
        hand.until("right code runs", [&] { return state() == GameWorkflow::State::Playing; }, 300);
        hand.until("the game reports its frames", [&] { return editor.session().game().frameStats()["framesPerSecond"].asNumber() > 0.0; }, 30);
        const ::Window game = hand.otherWindow();
        hand.focus(game);
        hand.hold(XK_d, true);
        std::this_thread::sleep_for(std::chrono::milliseconds{700});
        hand.hold(XK_d, false);
        hand.frames(3);
        hand.focusWindow();
        hand.until("the behaviour's own field is in the Inspector", [&] { return Hand::textIn("Walker.Walk/speed") != "(no field)"; });
        hand.shoot("playing");
        hand.fill("Walker.Walk/speed", "7");
        const auto speed = [&] { return named(editor, "Cube")->findComponent("Walker.Walk")->getProperty("speed").get<float>(); };
        hand.until("its value is edited while the game runs", [&] { return near(speed(), 7.0f) && state() == GameWorkflow::State::Playing; });
        hand.click("pause");
        hand.until("Pause", [&] { return state() == GameWorkflow::State::Paused; });
        hand.click("step");
        hand.click("pause");
        hand.until("and on", [&] { return state() == GameWorkflow::State::Playing; });
        const auto cubeEnded = [&] {
            const JsonParseResult dump = Json::parse(read(world));
            for (const JsonValue& entity : dump.value["entities"].getElements()) { if (entity["name"].asString() == "Cube") { return static_cast<float>(entity["position"].getElements().at(0).asNumber()); } }
            return -1.0f;
        };
        const auto began = [&] { return std::ranges::count_if(editor.session().log().entries(), [](const StudioLogEntry& entry) { return entry.message.find("loaded scene") != std::string::npos; }); };
        const auto before = hand.ask(began);
        hand.clickText("_Game");
        hand.click("reload-scene");
        hand.until("the running game loads the scene anew", [&] { return began() == before + 1 && state() == GameWorkflow::State::Playing; });
        hand.press("ctrl+shift+F5");
        // Where nothing has to be compiled the build may be over before anybody has looked: then the next game has begun.
        hand.until("Restart ends the game and builds", [&] { return state() == GameWorkflow::State::Building || began() > before + 1; });
        const float ended = cubeEnded();
        hand.until("the cube was back where the scene has it", [&] { return near(ended, 0.0f, 0.0001f); });
        hand.until("and starts it anew", [&] { return state() == GameWorkflow::State::Playing && editor.session().game().frameStats()["framesPerSecond"].asNumber() > 0.0; }, 300);
        hand.focus(hand.otherWindow());
        hand.focusWindow();
        hand.click("stop");
        hand.until("Stop ends it", [&] { return state() == GameWorkflow::State::Idle && !editor.session().game().player().isRunning(); });
        hand.until("and keeps the edit, but not where the cube went", [&] { return near(speed(), 7.0f) && near(vectorOf(editor, "Cube", "position").x, 0.0f, 0.0001f); });
        std::cout << "the cube went to " << read(world) << std::endl;

        write("#include <cstdlib>\n" + with("    std::abort();\n"));
        hand.click("play");
        hand.until("a game with a fatal bug starts", [&] { return state() == GameWorkflow::State::Playing; }, 300);
        hand.until("its end is noticed", [&] { return state() == GameWorkflow::State::Idle && !editor.session().game().lastFailure().empty(); }, 30);
        hand.frames(3);
        hand.shoot("crashed");
        hand.press("ctrl+s");
        hand.until("and the editor saves the scene as before", [&] { return !editor.session().isModified(); });
    }

    /** @brief The game under a debugger: a breakpoint, steps, variables, a halt, a crash. */
    void debugging(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const auto game = [&]() -> GameWorkflow& { return editor.session().game(); };
        const auto halted = [&] { return game().debugger().isHalted() && !game().debugger().frames().empty(); };
        const std::string problem = hand.ask([&] {
            const std::string wrong = editor.session().createProject("Walker", (work / "Walker").string(), "game-3d");
            if (wrong.empty()) { (void)editor.session().createBehaviour("Walk", editor.session().create("mesh.box", {}, StudioVector3{})); }
            return wrong;
        });
        if (!problem.empty()) { throw Failure{problem}; }
        const fs::path source = work / "Walker/Source/Walk.cpp";
        const std::string plain = read(source);
        const auto with = [&](const std::string& extra) { std::string text = plain; return text.insert(text.find("    const Vector3 direction"), extra); };
        const auto write = [&](const std::string& text) { std::ofstream{source, std::ios::binary} << text; };
        write(with("    const float pace = speed * elapsed;\n    travelled += pace;\n").replace(plain.find("void Walk::onUpdate"), 0, "static float travelled = 0.0f;\n\n"));
        (void)hand.ask([&] { editor.window().openCode("Source/Walk.cpp"); return 0; });
        const auto file = [&] { return editor.window().code().active(); };
        hand.until("the code is shown", [&] { return file() != nullptr && file()->text.bytes().find("travelled += pace") != std::string::npos && editor.window().codePane().view().getWidth() > 300; });
        const auto lineOf = [&](const std::string& what) {
            return hand.ask([&] {
                for (std::size_t line = 0; line < file()->text.lineCount(); ++line) { if (file()->text.line(line).find(what) != std::string::npos) { return line; } }
                throw Failure{"no line has '" + what + "'"};
            });
        };
        const auto placeIn = [&](std::size_t line, std::size_t byte, bool number) {
            return hand.ask([&] {
                const CodeView& view = editor.window().codePane().view();
                const auto corner = view.localToScreen(view.getLayoutBounds());
                const auto at = view.placeOf({line, byte});
                return Hand::Point{corner.getMinX() + (number ? view.gutter() / 2 : at.getX() + 4), corner.getMinY() + at.getY() + view.lineHeight() / 2};
            });
        };
        const std::size_t pace = lineOf("const float pace");
        const auto points = [&] { return game().breakpoints().in(source.string()); };
        hand.click(placeIn(pace, 0, true));
        hand.until("a click on a line's number sets a breakpoint", [&] { return points() == Breakpoints::Lines{pace}; });
        hand.press("F9");
        hand.until("F9 takes it away", [&] { return points().empty(); });
        hand.press("F9");

        hand.click("debug");
        hand.until("Debug builds the game", [&] { return game().state() == GameWorkflow::State::Building; });
        hand.until("which stops at the breakpoint", halted, 300);
        const auto at = [&] { return file() != nullptr ? editor.window().code().haltedAt(*file()) : std::nullopt; };
        hand.until("and the line is shown", [&] { return at() == pace && editor.window().dock().isShown("debugger"); });
        const auto row = [](const std::string& beginning) {
            return Hand::search([&beginning](const cnaui::scene::Node& node) {
                const auto* labeled = dynamic_cast<const cnaui::scene::control::Labeled*>(&node);
                return labeled != nullptr && labeled->getText().starts_with(beginning);
            }) != nullptr;
        };
        hand.until("with the variables there", [&] { return row("elapsed = ") && row("this = "); });
        hand.focusWindow();  // There is no window manager here that would let the editor take the keyboard.
        hand.press("F10");
        hand.until("F10 goes on by a line", [&] { return at() == pace + 1; });
        hand.click("debug-watch");
        hand.type("speed + 1");
        hand.press("Return");
        hand.until("an expression is watched", [&] { return row("speed + 1 = 4"); });
        hand.move(placeIn(pace, 26, false));  // speed
        hand.until("a name under the pointer tells its value", [&] { return editor.window().codePane().view().note().starts_with("speed = 3"); });
        hand.shoot("debugging");
        hand.click(placeIn(pace, 0, true));
        hand.until("the breakpoint is taken away while the game is halted", [&] { return points().empty(); });
        hand.press("F5");
        hand.until("F5 lets it run", [&] { return game().debugger().state() == DebugAdapter::State::Running && !at(); });
        hand.until("and it draws", [&] { return game().frameStats()["framesPerSecond"].asNumber() > 0.0; }, 30);
        hand.shoot("running-debugged");
        hand.focusWindow();
        hand.click(placeIn(pace, 0, true));
        hand.until("a breakpoint set meanwhile stops it", [&] { return halted() && at() == pace; }, 30);
        hand.press("F9");
        hand.click("play");
        hand.until("Continue is where Play was", [&] { return game().debugger().state() == DebugAdapter::State::Running; });
        hand.until("Halt can be pressed", [&] { const auto* halt = Hand::search(Hand::id("debug-halt")); return halt != nullptr && !halt->isDisabled(); });
        hand.click("debug-halt");
        hand.until("Halt stops it anywhere", halted, 30);
        hand.shoot("halted");
        hand.press("shift+F5");
        hand.until("Stop ends a game that is halted", [&] { return game().state() == GameWorkflow::State::Idle && !game().debugger().isActive() && !game().player().isRunning(); });

        // A crash is shown where it happens instead of ending the game.
        write(with("    int* nowhere = nullptr;\n    *nowhere = 1;\n"));
        (void)hand.ask([&] { editor.window().openCode("Source/Walk.cpp"); return 0; });  // It halted in other code.
        hand.until("the changed file is read", [&] { return file()->text.bytes().find("*nowhere") != std::string::npos; });
        const std::size_t crash = lineOf("*nowhere");
        hand.press("ctrl+F5");
        hand.until("Ctrl+F5 debugs too, and the crash is shown", [&] { return halted() && at() == crash && game().debugger().detail() == "SIGSEGV"; }, 300);
        hand.focusWindow();
        hand.shoot("crash");
        hand.press("F5");
        hand.until("after which the game is over", [&] { return game().state() == GameWorkflow::State::Idle && game().lastFailure().find("SIGSEGV") != std::string::npos; }, 30);

        (void)lineOf("*nowhere");
        hand.click(placeIn(crash, 0, true));
        hand.until("breakpoints are kept for the next time", [&] { return read(work / "config/cna-studio/breakpoints.json").find("\"Source/Walk.cpp\"") != std::string::npos; });
        hand.click("play");
        hand.until("Play still plays without a debugger", [&] { return game().state() == GameWorkflow::State::Playing && !game().debugger().isActive(); }, 300);
        hand.until("and the crash ends it", [&] { return game().state() == GameWorkflow::State::Idle; }, 30);
    }

    /** @brief Milestone 4: files, tabs, finding, the clipboard, unsaved changes, and how long texts behave. */
    void writing(Hand& hand, const fs::path& work)
    {
        EditorGame& editor = hand.editor();
        const fs::path sources = work / "MovingCube" / "Source";
        const std::string mover = read(sources / "Mover.cpp");
        const auto file = [&] { return editor.window().code().active(); };
        const auto text = [&] { return file()->text.bytes(); };
        const auto openByName = [&](const std::string& name) {
            hand.click("code-filter");
            hand.press("ctrl+a");
            hand.type(name);
            hand.press("Return");
            hand.until(name + " is open", [&] { return file() != nullptr && file()->name.find(name) != std::string::npos; });
        };
        hand.click("mode-code");
        hand.until("the Code mode shows a source file", [&] { return editor.window().isCodeShown() && file() != nullptr && file()->name == "Source/Mover.cpp"; });

        // Finding and replacing.
        hand.press("ctrl+f");
        hand.type("speed");
        hand.press("Return");
        hand.click("code-replace");
        hand.type("pace");
        hand.click("replace-one");
        hand.until("one is replaced", [&] { return text().find("\"pace\"") != std::string::npos && text().find("Mover::speed") != std::string::npos; });
        hand.click("replace-all");
        hand.until("all are replaced", [&] { return text().find("speed") == std::string::npos; });
        hand.press("Escape");
        hand.press("ctrl+z");
        hand.press("ctrl+z");
        hand.until("undo brings each back in one step", [&] { return text() == mover && !file()->text.isModified(); });

        // The clipboard, and a line that is moved.
        hand.press("ctrl+Home");
        hand.press("shift+End");
        hand.press("ctrl+c");
        hand.press("End");
        hand.press("Return");
        hand.press("ctrl+v");
        hand.until("a line is copied", [&] { return file()->text.line(1) == file()->text.line(0) && file()->text.isModified(); });
        hand.press("ctrl+slash");
        hand.until("and made a comment", [&] { return file()->text.line(1).starts_with("// #include"); });

        // Unsaved changes are not lost by closing.
        hand.click("close/Source/Mover.cpp");
        hand.clickText("Cancel");
        hand.until("Cancel keeps the file", [&] { return file() != nullptr && file()->text.isModified(); });
        hand.click("close/Source/Mover.cpp");
        hand.shoot("unsaved");
        hand.clickText("Discard");
        hand.until("Discard closes it", [&] { return editor.window().code().files().empty(); });
        if (read(sources / "Mover.cpp") != mover) { throw Failure{"the file on disk is as it was"}; }

        // Searching the project.
        hand.press("ctrl+shift+f");
        hand.type("translate(");
        hand.press("Return");
        hand.until("a match in the project is opened and selected", [&] { return file() != nullptr && file()->cursor.selectedText() == "translate("; });
        hand.press("ctrl+s");
        hand.click("code-search");
        hand.press("ctrl+a");
        hand.press("BackSpace");

        // Long files.
        std::cout << "| Lines | Frame while typing, median | 99th percentile | Frame while scrolling, median | 99th percentile | Drawing the text |\n";
        std::string longest;
        for (const int lines : {1'000, 10'000, 100'000})
        {
            const std::string name = "Long" + std::to_string(lines);
            {
                std::ofstream out{sources / (name + ".cpp"), std::ios::binary};
                for (int i = 0; i < lines; ++i) { out << (i % 5 == 0 ? "/* part */ void " : "    const auto ") << "value" << i << " = compute(\"text\", " << i << ".5f, other); // note\n"; }
            }
            hand.until(name + " is listed", [&] {
                const auto all = editor.window().code().projectFiles();
                return std::find(all.begin(), all.end(), "Source/" + name + ".cpp") != all.end();
            });
            std::this_thread::sleep_for(std::chrono::milliseconds{1100});
            openByName(name);
            hand.press("ctrl+End");
            hand.press("ctrl+Home");
            const auto percentile = [](std::vector<double> times, double part) { std::sort(times.begin(), times.end()); return times.empty() ? 0.0 : times[static_cast<std::size_t>(part * static_cast<double>(times.size() - 1))]; };
            (void)hand.takeFrameTimes();
            hand.type("int typed = 0; int more = typed + 1; int last = more;");
            const std::vector<double> typing = hand.takeFrameTimes();
            hand.move(hand.find("code", Hand::id("code")));
            (void)hand.takeFrameTimes();
            hand.wheel(15);
            const std::vector<double> scrolling = hand.takeFrameTimes();
            const double drawing = hand.ask([&] { return editor.window().codePane().view().drawTime(); });
            hand.until("it scrolls and is written in", [&] { return file()->scrollY > 100 && file()->text.line(0).starts_with("int typed = 0; int more"); });
            char row[200];
            std::snprintf(row, sizeof row, "| %d | %.1f ms | %.1f ms | %.1f ms | %.1f ms | %.2f ms |", lines, percentile(typing, 0.5), percentile(typing, 0.99), percentile(scrolling, 0.5), percentile(scrolling, 0.99), drawing);
            std::cout << row << std::endl;
            if (percentile(typing, 0.5) > 100.0) { throw Failure{"typing keeps up with the hand"}; }
        }
        hand.shoot("long");
    }
}

/** @brief Files from outside, the preferences that matter at the next start, and leaving with unsaved work. */
void leaving(Hand& hand, const fs::path& work)
{
    EditorGame& editor = hand.editor();
    const fs::path assets = work / "MovingCube/Assets", outside = work / "outside";
    fs::create_directories(outside);
    for (const char* name : {"dropped file.png", "placed.png", "chosen.png"}) { fs::copy_file(work / "HelloSprites/Assets/Textures/player.png", outside / name); }

    const auto middleOf = [&](const char* id) { return hand.find(id, Hand::id(id)); };
    hand.dropFile(outside / "dropped file.png", middleOf("assets"));
    hand.until("a file from another program is copied into the project", [&] { return fs::exists(assets / "dropped file.png") && editor.session().studio().getAssets().findByPath("Assets/dropped file.png") != nullptr; });
    hand.dropFile(outside / "placed.png", hand.ask([&] { return onScreen(editor, {-2.0f, 0.0f, 1.0f}); }));
    hand.until("and dropped into the picture it is placed there", [&] {
        const StudioEntity* placed = named(editor, "placed");
        return fs::exists(assets / "placed.png") && placed != nullptr && near(vectorOf(editor, "placed", "position").x, -2.0f, 0.1f) && near(vectorOf(editor, "placed", "position").z, 1.0f, 0.1f);
    });
    hand.shoot("dropped");
    hand.click("asset-import");
    const Hand::Point name = hand.find("the name in the dialog", Hand::text("Name:"));
    hand.click(Hand::Point{name.first + 100, name.second});
    hand.type((outside / "chosen.png").string());
    hand.shoot("import");
    hand.press("Return");
    hand.until("what is chosen in the dialog is imported", [&] { return fs::exists(assets / "chosen.png"); });

    // Another editor, started without a project: it opens the last one, unless that is not wanted.
    const auto startAnother = [&](bool reopens) {
        pid_t child = 0;
        std::string program = CNA_STUDIO_TEST_EDITOR;
        char* arguments[] = {program.data(), nullptr};
        if (::posix_spawn(&child, program.c_str(), nullptr, nullptr, arguments, environ) != 0) { throw Failure{"the editor does not start"}; }
        const ::Window window = hand.otherWindow();
        std::string title;
        for (int i = 0; i < (reopens ? 100 : 30) && title.find("MovingCube") == std::string::npos; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds{50}); title = hand.titleOf(window); }
        hand.pressClose(window);
        int status = -1;
        for (int i = 0; i < 200 && ::waitpid(child, &status, WNOHANG) == 0; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds{50}); }
        if (status == -1) { ::kill(child, SIGKILL); (void)::waitpid(child, &status, 0); throw Failure{"the close button does not end an editor without unsaved work"}; }
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) { throw Failure{"an editor that is closed ends with an error"}; }
        if ((title.find("MovingCube") != std::string::npos) != reopens) { throw Failure{std::string{"at its start the editor "} + (reopens ? "does not open the last project: " : "opens a project: ") + title}; }
        std::cout << "ok: another editor " << (reopens ? "opens the last project" : "begins with the first page") << ", and ends at its close button" << std::endl;
        hand.focusWindow();
    };
    hand.press("ctrl+s");
    hand.until("the scene is saved", [&] { return !editor.session().isModified(); });
    startAnother(true);
    hand.clickText("_Edit");
    hand.click("preferences");
    hand.click("pref-reopen");
    hand.click("pref-jobs");
    hand.press("ctrl+a");
    hand.type("2");
    hand.clickText("OK");
    hand.until("preferences are kept", [&] {
        const StudioPreferences kept = StudioPreferencesStore{StudioPreferencesStore::defaultPath()}.load().preferences;
        return !kept.reopenLastProject && kept.buildJobs == 2;
    });
    startAnother(false);

    // Leaving. The test's editor stays, so that it can be asked.
    bool left = false;
    (void)hand.ask([&] { editor.window().onQuit = [&left] { left = true; }; return 0; });
    hand.click(hand.find("Cube", Hand::text("Cube")));
    hand.fill("CNA.Transform/position/X", "3.5");
    hand.until("something is not saved", [&] { return editor.session().isModified(); });
    hand.pressClose();
    (void)hand.find("the question", Hand::text("Cancel"));
    hand.shoot("leaving");
    hand.pressClose();
    hand.frames(5);
    hand.clickText("Cancel");
    hand.frames(5);
    hand.until("the close button asks once, and Cancel stays", [&] { return !left && editor.session().isModified() && Hand::search(Hand::text("Cancel")) == nullptr; });
    if (geteuid() == 0) { std::cout << "root may write anywhere: a scene that cannot be saved is not tested\n"; return; }
    // Where nothing can be written, nothing is lost: neither the work nor what the file had.
    const fs::path scenes = work / "MovingCube/Scenes", file = scenes / "Main.cnascene";
    const std::string kept = read(file);
    fs::permissions(scenes, fs::perms::owner_read | fs::perms::owner_exec);
    hand.press("ctrl+q");
    hand.clickText("Save");
    (void)hand.find("the reason", Hand::text("The scene was not saved."));
    hand.shoot("not-saved");
    hand.clickText("OK");
    hand.frames(5);
    fs::permissions(scenes, fs::perms::owner_all);
    hand.until("a scene that cannot be written keeps the editor open", [&] { return !left && editor.session().isModified() && read(file) == kept; });
    hand.press("ctrl+q");
    hand.clickText("Save");
    hand.until("Save saves and leaves", [&] { return left && !editor.session().isModified(); });
    (void)hand.ask([&] { left = false; return 0; });
    hand.fill("CNA.Transform/position/X", "4.5");
    hand.until("something is not saved again", [&] { return editor.session().isModified(); });
    hand.pressClose();
    hand.clickText("Discard");
    hand.until("Discard leaves without", [&] { return left; });
    const std::string scene = read(work / "MovingCube/Scenes/Main.cnascene");
    if (scene.find("3.5") == std::string::npos || scene.find("4.5") != std::string::npos) { throw Failure{"the file has the wrong value"}; }
}

int main(int argc, char** argv)
{
    std::string scenario, graphics;
    fs::path work, examples;
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument{argv[i]};
        if (argument.starts_with("--work-dir=")) { work = fs::absolute(argument.substr(11)); }
        else if (argument.starts_with("--examples=")) { examples = fs::absolute(argument.substr(11)); }
        else if (argument.starts_with("--graphics=")) { graphics = argument.substr(11); }
        else { scenario = argument; }
    }
    const std::map<std::string, void (*)(Hand&, const fs::path&)> scenarios{{"editing", editing}, {"assets", assets}, {"upkeep", upkeep}, {"recovery", recovery}, {"layout", layout}, {"code", writing}, {"behaviour", behaviour}, {"debugging", debugging}, {"sprites", sprites}, {"interface", menus}, {"tiles", tiles}, {"plugins", plugins}, {"leaving", leaving}, {"old", oldProject}};
    if (work.empty() || (!scenarios.contains(scenario))) { std::cerr << "usage: SCENARIO --work-dir=DIRECTORY\n"; return 2; }
    fs::remove_all(work);
    fs::create_directories(work);

    // Not the settings and the unsaved work of whoever runs this.
    ::setenv("XDG_CONFIG_HOME", (work / "config").c_str(), 1);
    ::setenv("XDG_STATE_HOME", (work / "state").c_str(), 1);

    PluginHost host;
    EditorSession session;
    if (scenario == "plugins")
    {
        (void)studioLoadPlugins(host, session.studio(), CNA_STUDIO_TEST_PLUGIN_DIR, {});
        addTestPanel(session.studio());
    }
    if (scenario != "behaviour" && scenario != "sprites" && scenario != "interface" && scenario != "debugging")
    {
        for (const char* example : {"MovingCube", "HelloSprites"}) { fs::copy(examples / example, work / example, fs::copy_options::recursive); }
        const std::string project = (work / "MovingCube" / "MovingCube.cnaproject").string();
        if (scenario == "recovery")
        {
            // An editor that is killed before anything was saved.
            const pid_t child = ::fork();
            if (child == 0)
            {
                EditorSession earlier;
                earlier.recovery().setIntervalSeconds(0.001);
                if (!earlier.openProject(project)) { ::_exit(1); }
                (void)earlier.rename(earlier.create("mesh.sphere", {}, StudioVector3{2.0f, 0.5f, 0.0f}), "Forgotten");
                std::this_thread::sleep_for(std::chrono::milliseconds{20});
                earlier.poll();
                ::raise(SIGKILL);
            }
            int status = 0;
            if (child < 0 || ::waitpid(child, &status, 0) != child || !WIFSIGNALED(status) || WTERMSIG(status) != SIGKILL) { std::cerr << "the earlier editor was not killed\n"; return 1; }
        }
        if (scenario == "layout")
        {
            StudioDockTree tree;
            (void)tree.addPanel(tree.root(), "view");
            const StudioDockNodeId below = tree.split(tree.root(), StudioDockSide::Bottom, 0.3f);
            for (const char* panel : {"assets", "console", "build", "problems", "gone"}) { (void)tree.addPanel(below, panel); }
            (void)tree.addPanel(tree.split(tree.findPanel("view"), StudioDockSide::Left, 0.4f), "inspector");
            (void)tree.addPanel(tree.split(tree.findPanel("inspector"), StudioDockSide::Left, 0.4f), "scene");
            if (!StudioWorkspaceStore{(fs::path{getStudioConfigDirectory()} / "editor-layout.json").string()}.saveNamed("scene", tree.toJson())) { std::cerr << "no layout written\n"; return 1; }
        }
        if (scenario != "recovery" && !session.openProject(scenario == "old" ? (work / "HelloSprites" / "HelloSprites.cnaproject").string() : project)) { std::cerr << "the example does not open\n"; return 1; }
    }
    CNA::GraphicsRendererType renderer{};
    if (!graphics.empty() && CNA::tryParseGraphicsRendererName(graphics, renderer)) { CNA::GraphicsRendererSelection::SetPreferred(renderer); }

    int code = 0;
    std::optional<std::thread> script;
    {
        EditorGame editor{session, 1440, 900, true};  // As large as the same on a screen that shows everything larger.
        std::unique_ptr<Hand> hand;
        std::atomic<bool> over = false;
        editor.onFrame = [&] {
            if (over) { editor.Exit(); return; }
            if (hand == nullptr)
            {
                hand = std::make_unique<Hand>(editor, work);
                script.emplace([&] {
                    try
                    {
                        hand->focusWindow();
                        scenarios.at(scenario)(*hand, work);
                    }
                    catch (const Failure& failure) { std::cerr << "FAILED: " << failure.what << std::endl; code = 1; }
                    catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << std::endl; code = 1; }
                    over = true;
                });
            }
            hand->frame();
        };
        editor.Run();
        script->join();
        session.game().stop();
    }
    studioUnloadPlugins(host, session.studio());
    if (code != 0) { for (const StudioLogEntry& entry : session.log().entries()) { std::cerr << StudioLog::toTextLine(entry) << "\n"; } }
    return code;
}
