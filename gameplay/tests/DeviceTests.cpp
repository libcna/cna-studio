// SPDX-License-Identifier: MS-PL
/**
 * @file DeviceTests.cpp
 * @brief Whether a running game hears the mouse and the gamepad, and is heard itself.
 *
 *     cna-gameplay-device-tests <work directory>       (under xvfb-run)
 *
 * The game is a process of its own, this same program with `--project` first. The mouse is moved
 * through the X server, the gamepad is one that SDL makes up inside the game, and what goes to the
 * sound card is written to a file by SDL's `disk` driver and measured. That says that the right
 * sounds come out at the right side and strength; how it sounds to a person it does not say.
 */
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Game.hpp"
#include "CNA/Gameplay/World.hpp"

#include <SDL3/SDL.h>

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace CNA::Gameplay;

// --- in the game ----------------------------------------------------------------------------------

/** @brief Plays with a gamepad that does not exist, moves the sounds, and writes down what the input says. */
class Probe final : public Behaviour
{
public:
    static void describe(ComponentType<Probe>&) {}

protected:
    void onStart() override
    {
        SDL_VirtualJoystickDesc pad;
        SDL_INIT_INTERFACE(&pad);
        pad.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        pad.naxes = SDL_GAMEPAD_AXIS_COUNT;
        pad.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        pad.name = "Made up";
        device_ = SDL_AttachVirtualJoystick(&pad);
        stick_ = SDL_OpenJoystick(device_);
        if (stick_ == nullptr) { std::cerr << "no gamepad: " << SDL_GetError() << std::endl; }
        out_.open(std::getenv("CNA_PROBE_FILE"));
    }

    void onUpdate(float elapsed) override
    {
        const float before = time_;
        time_ += elapsed;
        const auto at = [&](float when) { return before < when && time_ >= when; };

        if (at(0.5f)) { SDL_SetJoystickVirtualAxis(stick_, SDL_GAMEPAD_AXIS_LEFTX, 32767); }
        if (at(1.0f)) { SDL_SetJoystickVirtualAxis(stick_, SDL_GAMEPAD_AXIS_LEFTX, 0); SDL_SetJoystickVirtualAxis(stick_, SDL_GAMEPAD_AXIS_LEFTY, -32767); }
        if (at(1.5f)) { SDL_SetJoystickVirtualAxis(stick_, SDL_GAMEPAD_AXIS_LEFTY, 0); SDL_SetJoystickVirtualButton(stick_, SDL_GAMEPAD_BUTTON_SOUTH, true); }
        if (at(2.0f)) { SDL_SetJoystickVirtualButton(stick_, SDL_GAMEPAD_BUTTON_SOUTH, false); SDL_SetJoystickVirtualAxis(stick_, SDL_GAMEPAD_AXIS_LEFTX, -32767); }
        if (at(2.5f)) { SDL_CloseJoystick(stick_); SDL_DetachVirtualJoystick(device_); }

        Entity* moving = world().find("Moving");
        if (at(1.5f)) { moving->transform().position.x = 5.0f; }
        if (at(3.0f)) { moving->get<AudioSource>()->stop(); }
        if (at(3.5f)) { world().find("Loud")->get<AudioSource>()->play(); }
        if (at(4.5f)) { world().find("Quiet")->get<AudioSource>()->play(); }
        if (at(5.5f)) { moving->get<AudioSource>()->play(); }
        if (at(6.0f)) { world().destroy(*moving); }
        if (at(7.0f)) { world().quit(); }

        out_ << time_ << ' ' << input().pointer().x << ' ' << input().pointer().y << ' ' << input().wheel() << ' ' << input().axis("MoveX") << ' ' << input().axis("MoveY") << ' '
             << input().wasPressed("Jump") << ' ' << input().isDown("Jump") << ' ' << input().wasPressed("Fire") << ' ' << input().isDown("Fire") << ' ' << input().isKeyDown("MouseRight") << std::endl;
    }

private:
    SDL_JoystickID device_ = 0;
    SDL_Joystick* stick_ = nullptr;
    std::ofstream out_;
    float time_ = 0.0f;
};
CNA_GAMEPLAY_COMPONENT(Probe, "Test.Probe")

// --- outside --------------------------------------------------------------------------------------

namespace
{
    constexpr int kRate = 44100;
    constexpr const char* kTitle = "A Test of Devices";
    /** @brief A PNG of two by two pixels: red and green, blue and white. */
    constexpr unsigned char kIcon[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xB6, 0x0D, 0x24, 0x00, 0x00, 0x00, 0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0,
        0x1F, 0x0C, 0x81, 0x34, 0x18, 0x00, 0x00, 0x49, 0xC8, 0x09, 0xF7, 0x03, 0xD9, 0x64, 0xF1, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE,
        0x42, 0x60, 0x82};
    int failures = 0;

    void expect(bool held, const std::string& what)
    {
        std::cout << (held ? "  ok    " : "  FAIL  ") << what << std::endl;
        if (!held) { ++failures; }
    }

    /** @brief A second of a tone, half as strong as can be. */
    void tone(const fs::path& file, int hertz)
    {
        std::string data = "RIFF";
        const auto put = [&data](std::uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) { data += static_cast<char>(value >> (8 * i)); } };
        put(36 + kRate * 2, 4);
        data += "WAVEfmt ";
        put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(kRate * 2, 4); put(2, 2); put(16, 2);
        data += "data";
        put(kRate * 2, 4);
        for (int i = 0; i < kRate; ++i) { put(static_cast<std::uint32_t>(static_cast<std::int32_t>(16000.0 * std::sin(2.0 * std::numbers::pi * hertz * i / kRate))) & 0xFFFFu, 2); }
        std::ofstream{file, std::ios::binary} << data;
    }

    struct Seen { float time, x, y, wheel, moveX, moveY; bool jumped, jumping, fired, firing, right; };

    /** @brief How strong a tone is in a twentieth of a second, left and right. 1 is as strong as can be. */
    struct Heard { double left, right; };
    Heard strength(const std::vector<std::int16_t>& samples, std::size_t window, int hertz)
    {
        constexpr std::size_t kWindow = kRate / 20;
        double sums[2][2]{};
        for (std::size_t i = 0; i < kWindow; ++i)
        {
            const double angle = 2.0 * std::numbers::pi * hertz * static_cast<double>(i) / kRate;
            for (std::size_t side = 0; side < 2; ++side)
            {
                const double value = samples[(window * kWindow + i) * 2 + side] / 32768.0;
                sums[side][0] += value * std::cos(angle);
                sums[side][1] += value * std::sin(angle);
            }
        }
        return {std::hypot(sums[0][0], sums[0][1]) * 2.0 / kWindow, std::hypot(sums[1][0], sums[1][1]) * 2.0 / kWindow};
    }

    ::Window windowOf(Display* display)
    {
        for (int i = 0; i < 400; ++i)
        {
            ::Window root = 0, parent = 0, found = 0;
            ::Window* children = nullptr;
            unsigned count = 0;
            XQueryTree(display, DefaultRootWindow(display), &root, &parent, &children, &count);
            for (unsigned k = 0; k < count; ++k)
            {
                XWindowAttributes about;
                if (XGetWindowAttributes(display, children[k], &about) != 0 && about.map_state == IsViewable && about.width > 200) { found = children[k]; }
            }
            if (children != nullptr) { XFree(children); }
            if (found != 0) { return found; }
            std::this_thread::sleep_for(std::chrono::milliseconds{50});
        }
        return 0;
    }
}

/** @brief A property of a window: its bytes, or its numbers of 32 bits, which Xlib gives as longs. */
template <typename T> std::vector<T> propertyOf(Display* display, ::Window window, const char* name)
{
    ::Atom type = 0;
    int bits = 0;
    unsigned long count = 0, left = 0;
    unsigned char* data = nullptr;
    XGetWindowProperty(display, window, XInternAtom(display, name, False), 0, 1 << 16, False, AnyPropertyType, &type, &bits, &count, &left, &data);
    std::vector<T> values;
    if (data != nullptr && bits == (sizeof(T) == 1 ? 8 : 32)) { values.assign(reinterpret_cast<const T*>(data), reinterpret_cast<const T*>(data) + count); }
    if (data != nullptr) { XFree(data); }
    return values;
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string_view{argv[1]}.starts_with("--"))
    {
        return runGame(std::make_shared<ComponentTypes>(ComponentTypes::withRegistered()), argc, argv, {.title = kTitle});
    }
    if (argc != 2) { std::cerr << "usage: cna-gameplay-device-tests <work directory>\n"; return 2; }
    const fs::path work = fs::absolute(argv[1]);
    fs::remove_all(work);
    fs::create_directories(work / "Assets");
    fs::create_directories(work / "Scenes");
    const auto sound = [&](const char* file, const char* id, int hertz, const char* settings) {
        tone(work / "Assets" / file, hertz);
        std::ofstream{work / "Assets" / (std::string{file} + ".cnaasset")} << "{\"formatVersion\":1,\"id\":\"" << id << "\",\"type\":\"SoundEffect\",\"importer\":\"CNA.SoundEffectImporter\",\"settings\":{" << settings << "}}";
    };
    constexpr const char* kMoving = "00000000-0000-4000-b000-000000000001", *kLoud = "00000000-0000-4000-b000-000000000002", *kQuiet = "00000000-0000-4000-b000-000000000003";
    sound("moving.wav", kMoving, 440, "");
    sound("loud.wav", kLoud, 1000, "");
    sound("quiet.wav", kQuiet, 1500, "\"importVolume\":0.5");
    std::ofstream{work / "Devices.cnaproject"} << R"({"formatVersion":1,"name":"Devices","projectType":"CnaGameplay","assetDirectory":"Assets","startupScene":"Scenes/Main.cnascene","scenes":["Scenes/Main.cnascene"]})";
    const auto entity = [](int id, const char* name, const std::string& position, const std::string& component) {
        return "{\"id\":\"00000000-0000-4000-8000-00000000000" + std::to_string(id) + "\",\"name\":\"" + name + "\",\"components\":{\"CNA.Transform\":{\"position\":" + position + "}," + component + "}}";
    };
    const auto source = [](const char* clip, const std::string& more) { return std::string{"\"CNA.AudioSource\":{\"clip\":\""} + clip + "\"" + more + "}"; };
    std::ofstream{work / "Scenes/Main.cnascene"} << R"({"formatVersion":2,"coordinates":"yUp","sceneId":"00000000-0000-4000-9000-000000000001","name":"Main","entities":[)"
        << entity(1, "Camera", "[0,0,0]", "\"CNA.Camera\":{\"isPrimary\":true},\"Test.Probe\":{}") << ','
        << entity(2, "Moving", "[-5,0,0]", source(kMoving, ",\"playOnAwake\":true,\"loop\":true,\"is3D\":true")) << ','
        << entity(3, "Loud", "[0,0,0]", source(kLoud, "")) << ',' << entity(4, "Quiet", "[0,0,0]", source(kQuiet, "")) << "]}";

    std::ofstream{work / "Icon.png", std::ios::binary}.write(reinterpret_cast<const char*>(kIcon), sizeof kIcon);
    std::string title;
    std::vector<unsigned long> icon;
    const fs::path record = work / "input.txt", audio = work / "sound.raw", log = work / "game.log";
    int code = -1;
    std::thread game{[&] {
        const std::string command = "CNA_PROBE_FILE=\"" + record.string() + "\" SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=\"" + audio.string() + "\" timeout 60 \"" + fs::absolute(argv[0]).string()
                                    + "\" \"--project=" + (work / "Devices.cnaproject").string() + "\" --graphics=OPENGLES3 --size=640x480 > \"" + log.string() + "\" 2>&1";
        code = std::system(command.c_str());
    }};
    Display* display = XOpenDisplay(nullptr);
    const ::Window window = display != nullptr ? windowOf(display) : 0;
    if (window != 0)
    {
        const auto wait = [](int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds{milliseconds}); };
        const auto button = [&](unsigned which, bool down) { XTestFakeButtonEvent(display, which, down ? True : False, CurrentTime); XSync(display, False); wait(100); };
        // The window opens in one size and is then given the game's, which moves it.
        int x = -1, y = -1;
        for (int still = 0; still < 10;)
        {
            wait(50);
            int nowX = 0, nowY = 0;
            ::Window child = 0;
            XTranslateCoordinates(display, window, DefaultRootWindow(display), 0, 0, &nowX, &nowY, &child);
            still = nowX == x && nowY == y ? still + 1 : 0;
            x = nowX;
            y = nowY;
        }
        const std::vector<char> name = propertyOf<char>(display, window, "_NET_WM_NAME");
        title.assign(name.begin(), name.end());
        icon = propertyOf<unsigned long>(display, window, "_NET_WM_ICON");
        XSetInputFocus(display, window, RevertToParent, CurrentTime);
        XTestFakeMotionEvent(display, -1, x + 200, y + 150, CurrentTime);
        XSync(display, False);
        wait(200);
        for (const bool down : {true, false}) { button(1, down); }
        for (const bool down : {true, false}) { button(3, down); }
        for (int i = 0; i < 3; ++i) { button(4, true); button(4, false); }
        button(5, true);
        button(5, false);
        XTestFakeMotionEvent(display, -1, x + 400, y + 300, CurrentTime);
        XSync(display, False);
    }
    game.join();
    if (display != nullptr) { XCloseDisplay(display); }
    expect(code == 0 && window != 0, "the game runs in a window");
    if (code != 0) { std::cout << std::ifstream{log}.rdbuf(); }

    expect(title == kTitle, "its window is called what the game says: '" + title + "'");
    for (unsigned long& number : icon) { number &= 0xFFFFFFFFul; }
    expect(icon == std::vector<unsigned long>{2, 2, 0xFFFF0000ul, 0xFF00FF00ul, 0xFF0000FFul, 0xFFFFFFFFul}, "and has the icon that lies beside the project: " + std::to_string(icon.size()) + " numbers");

    // --- what the behaviour was told ---
    std::vector<Seen> seen;
    std::ifstream lines{record};
    for (Seen one{}; lines >> one.time >> one.x >> one.y >> one.wheel >> one.moveX >> one.moveY >> one.jumped >> one.jumping >> one.fired >> one.firing >> one.right;) { seen.push_back(one); }
    const auto count = [&](const std::function<bool(const Seen&)>& test) { return std::ranges::count_if(seen, test); };
    const auto during = [&](float from, float to, const std::function<bool(const Seen&)>& test) {
        return std::ranges::all_of(seen, [&](const Seen& one) { return one.time < from || one.time > to || test(one); });
    };
    expect(count([](const Seen& one) { return one.x == 200.0f && one.y == 150.0f; }) > 10 && !seen.empty() && seen.back().x == 400.0f && seen.back().y == 300.0f, "the pointer is where the mouse is, in pixels of the window");
    expect(count([](const Seen& one) { return one.fired; }) == 1 && count([](const Seen& one) { return one.firing; }) >= 2, "a click fires once and is held as long as the button");
    expect(count([](const Seen& one) { return one.right; }) >= 2, "the right button is another one");
    float up = 0.0f, down = 0.0f;
    for (const Seen& one : seen) { (one.wheel > 0.0f ? up : down) += one.wheel; }
    expect(up == 3.0f && down == -1.0f, "the wheel counts notches, away from the hand is more: " + std::to_string(up) + " and " + std::to_string(down));
    expect(during(0.6f, 0.95f, [](const Seen& one) { return one.moveX > 0.99f && std::fabs(one.moveY) < 0.01f; }), "the stick to the right is MoveX 1");
    expect(during(1.1f, 1.45f, [](const Seen& one) { return one.moveY > 0.99f && std::fabs(one.moveX) < 0.01f; }), "the stick away is MoveY 1");
    expect(count([](const Seen& one) { return one.jumped; }) == 1 && during(1.6f, 1.95f, [](const Seen& one) { return one.jumping; }), "button A jumps once");
    expect(during(2.1f, 2.45f, [](const Seen& one) { return one.moveX < -0.99f; }) && during(2.6f, 60.0f, [](const Seen& one) { return one.moveX == 0.0f && !one.jumping; }), "a gamepad that is unplugged lets go");

    // --- what was heard ---
    std::ifstream file{audio, std::ios::binary};
    const std::string bytes{std::istreambuf_iterator<char>{file}, {}};
    std::vector<std::int16_t> samples(bytes.size() / 2);
    for (std::size_t i = 0; i < samples.size(); ++i) { samples[i] = static_cast<std::int16_t>(static_cast<unsigned char>(bytes[i * 2]) | static_cast<unsigned char>(bytes[i * 2 + 1]) << 8); }
    struct Stretch { char what; int windows; Heard loudest; };
    std::vector<Stretch> stretches;
    const std::size_t windows = samples.size() / 2 / (kRate / 20);
    std::ofstream measured{work / "sound.txt"};
    for (std::size_t i = 0; i < windows; ++i)
    {
        const Heard moving = strength(samples, i, 440), loud = strength(samples, i, 1000), quiet = strength(samples, i, 1500);
        measured << static_cast<double>(i) / 20.0 << "  440 " << moving.left << ' ' << moving.right << "  1000 " << loud.left << ' ' << loud.right << "  1500 " << quiet.left << ' ' << quiet.right << '\n';
        const auto most = [](const Heard& one) { return std::max(one.left, one.right); };
        const double best = std::max({most(moving), most(loud), most(quiet)});
        const char what = best < 0.01 ? '.' : best == most(loud) ? 'L' : best == most(quiet) ? 'Q' : moving.left > moving.right ? '<' : '>';
        const Heard now = what == 'L' ? loud : what == 'Q' ? quiet : moving;
        if (stretches.empty() || stretches.back().what != what) { stretches.push_back({what, 0, {}}); }
        Stretch& last = stretches.back();
        ++last.windows;
        last.loudest = {std::max(last.loudest.left, now.left), std::max(last.loudest.right, now.right)};
    }
    std::string story;
    std::ostringstream told;
    // A window on the border of two stretches says nothing.
    std::erase_if(stretches, [](const Stretch& one) { return one.windows < 3; });
    for (const Stretch& one : stretches)
    {
        if (!story.empty() && story.back() == one.what) { continue; }
        story += one.what;
        told << "\n          " << one.what << ' ' << one.windows / 20.0 << " s, left " << one.loudest.left << ", right " << one.loudest.right;
    }
    const std::size_t first = story.starts_with(".") ? 1 : 0;
    expect(story.substr(first) == "<>.LQ>.", "the sounds come in their order, a loop until it is stopped or its entity is gone: " + told.str());
    const auto find = [&](char what) -> Stretch { for (const Stretch& one : stretches) { if (one.what == what) { return one; } } return {}; };
    const Stretch left = find('<'), loud = find('L'), quiet = find('Q');
    expect(left.loudest.left > left.loudest.right * 3.0 && left.loudest.left > 0.05, "a sound at the left is heard at the left");
    expect(loud.windows >= 18 && loud.windows <= 22 && std::fabs(loud.loudest.left - loud.loudest.right) < 0.02, "one without a place is heard on both sides, once");
    expect(loud.loudest.left > 0.1 && std::fabs(quiet.loudest.left / loud.loudest.left - 0.5) < 0.05, "a file with an import volume of a half is half as loud");
    std::cout << (failures == 0 ? "the devices work\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
