// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Sequence.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace CNA::Gameplay
{
    namespace
    {
        /** @brief The words of a line; nothing for an empty one and for a comment. */
        std::vector<std::string> wordsOf(std::string_view line)
        {
            std::vector<std::string> words;
            std::size_t at = 0;
            while (at < line.size())
            {
                while (at < line.size() && (line[at] == ' ' || line[at] == '\t' || line[at] == '\r')) { ++at; }
                if (at >= line.size() || (words.empty() && line[at] == '#')) { break; }
                std::string word;
                if (line[at] == '"')
                {
                    for (++at; at < line.size() && line[at] != '"'; ++at)
                    {
                        if (line[at] == '\\' && at + 1 < line.size()) { ++at; word += line[at] == 'n' ? '\n' : line[at]; }
                        else { word += line[at]; }
                    }
                    ++at;
                }
                else { while (at < line.size() && line[at] != ' ' && line[at] != '\t' && line[at] != '\r') { word += line[at++]; } }
                words.push_back(std::move(word));
            }
            return words;
        }

        std::vector<std::vector<std::string>> linesOf(std::string_view script)
        {
            std::vector<std::vector<std::string>> lines;
            while (!script.empty())
            {
                const std::size_t end = script.find('\n');
                lines.push_back(wordsOf(script.substr(0, end)));
                script = end == std::string_view::npos ? std::string_view{} : script.substr(end + 1);
            }
            return lines;
        }

        std::optional<float> number(const std::string& word)
        {
            float value = 0.0f;
            const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
            return error == std::errc{} && end == word.data() + word.size() ? std::optional<float>{value} : std::nullopt;
        }

        float soft(float t) { return t * t * (3.0f - 2.0f * t); }

        struct Shared
        {
            std::map<std::string, Sequence::Command, std::less<>> commands;
            std::set<std::string, std::less<>> said;
        };
        /** @brief What the sequences of one world have in common. It goes with the world. */
        std::map<const World*, Shared>& all()
        {
            static std::map<const World*, Shared> shared;
            return shared;
        }

        /** @brief How many words a line has at least and at most, by its first; {0, 0} for one that is not built in. */
        std::pair<std::size_t, std::size_t> wordsFor(std::string_view first)
        {
            static const std::map<std::string_view, std::pair<std::size_t, std::size_t>> kLines{
                {"wait", {2, 3}}, {"signal", {2, 2}}, {"enable", {2, 2}}, {"disable", {2, 2}}, {"move", {4, 6}}, {"turn", {4, 6}}, {"camera", {2, 2}},
                {"play", {3, 4}}, {"sound", {2, 2}}, {"silence", {2, 2}}, {"text", {3, 3}}, {"say", {3, 5}}, {"fade", {2, 3}}, {"scene", {2, 3}}, {"set", {3, 3}},
                {"if", {4, 6}}, {"unless", {4, 6}}, {"label", {2, 2}}, {"goto", {2, 2}}, {"speed", {2, 2}}, {"save", {1, 1}}, {"stop", {1, 1}}};
            const auto found = kLines.find(first);
            return found != kLines.end() ? found->second : std::pair<std::size_t, std::size_t>{0, 0};
        }
    }

    void Sequence::describe(ComponentType<Sequence>& type)
    {
        type.category("Core");
        type.field("script", &Sequence::script).tooltip("A line for each thing that happens: wait 2, move Gate to GateOpen in 2, say \"Guard\" \"It is open.\"");
        type.field("autoStart", &Sequence::autoStart).label("Start with the Scene");
    }

    void Trigger::describe(ComponentType<Trigger>& type)
    {
        type.category("Core");
        type.field("signal", &Trigger::signal).tooltip("What a Sequence's \"wait for\" waits for.");
        type.field("tag", &Trigger::tag).tooltip("Only what has this tag counts. Empty: everything.");
        type.field("once", &Trigger::once).tooltip("It stays said when they have left.");
    }

    void Sequence::addCommand(World& world, std::string name, Command command) { all()[&world].commands[std::move(name)] = std::move(command); }
    void Sequence::signal(World& world, const std::string& name) { all()[&world].said.insert(name); }
    void Sequence::withdraw(World& world, const std::string& name) { all()[&world].said.erase(name); }
    void Sequence::forget(const World& world) { all().erase(&world); }
    bool Sequence::isSaid(const World& world, const std::string& name)
    {
        const auto found = all().find(&world);
        return found != all().end() && found->second.said.contains(name);
    }

    std::vector<std::string> Sequence::check(std::string_view script)
    {
        std::vector<std::string> problems;
        const std::vector<std::vector<std::string>> lines = linesOf(script);
        std::set<std::string> labels;
        for (const auto& words : lines) { if (words.size() == 2 && words[0] == "label") { labels.insert(words[1]); } }
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const auto& words = lines[i];
            if (words.empty()) { continue; }
            const auto complain = [&](const std::string& why) { problems.push_back("line " + std::to_string(i + 1) + ": " + why); };
            const auto [least, most] = wordsFor(words[0]);
            if (most == 0) { continue; }  // The game's own; it knows.
            if (words.size() < least || words.size() > most) { complain("'" + words[0] + "' has " + std::to_string(words.size() - 1) + " words after it"); continue; }
            const std::string& last = words.back();
            if ((words[0] == "goto" || words[0] == "if" || words[0] == "unless") && !labels.contains(last)) { complain("there is no label '" + last + "'"); }
            if ((words[0] == "if" || words[0] == "unless") && words[words.size() - 2] != "goto") { complain("'" + words[0] + "' ends with: goto LABEL"); }
            if (words[0] == "wait" && words.size() == 2 && !number(words[1])) { complain("'" + words[1] + "' is not a number of seconds"); }
            if (words[0] == "wait" && words.size() == 3 && words[1] != "for") { complain("wait SECONDS, or wait for SIGNAL"); }
            if ((words[0] == "move" || words[0] == "turn") && (words[2] != "to" || (words.size() > 4 && (words.size() != 6 || words[4] != "in" || !number(words[5]))))) { complain(words[0] + " ENTITY to OTHER [in SECONDS]"); }
            if (words[0] == "fade" && words[1] != "in" && words[1] != "out") { complain("fade in, or fade out"); }
        }
        return problems;
    }

    void Sequence::complain(const std::string& why) const
    {
        world().log(LogLevel::Warning, "the sequence of '" + entity().name() + "', line " + std::to_string(line_ + 1) + ": " + why);
    }

    Entity* Sequence::named(const std::string& name) const
    {
        Entity* found = world().find(name);
        if (found == nullptr) { complain("there is no entity '" + name + "'"); }
        return found;
    }

    void Sequence::run(std::string_view label)
    {
        if (!read_) { lines_ = linesOf(script); read_ = true; }
        line_ = 0;
        busy_.reset();
        running_ = true;
        if (label.empty()) { return; }
        for (std::size_t i = 0; i < lines_.size(); ++i)
        {
            if (lines_[i].size() == 2 && lines_[i][0] == "label" && lines_[i][1] == label) { line_ = i + 1; return; }
        }
        complain("there is no label '" + std::string{label} + "'");
        line_ = lines_.size();
    }

    void Sequence::onStart()
    {
        for (const std::string& problem : check(script)) { world().log(LogLevel::Warning, "the sequence of '" + entity().name() + "', " + problem); }
        if (autoStart) { run(); }
    }

    void Sequence::onUpdate(float elapsed)
    {
        // Many lines in a frame, but not for ever: a script may go round without waiting.
        for (int steps = 0; running_ && line_ < lines_.size() && steps < 1000; ++steps)
        {
            if (busy_)
            {
                const bool over = busy_->go(elapsed);
                const bool skipped = !over && std::exchange(skipped_, false);
                if (!over && !skipped) { return; }
                // A line that is skipped is not left half done: the curtain is drawn back, the thing is where it was going.
                if (skipped && busy_->end) { busy_->end(); }
                busy_.reset();
                ++line_;
                elapsed = 0.0f;
                continue;
            }
            skipped_ = false;
            const std::vector<std::string>& words = lines_[line_];
            if (words.empty() || begin(words)) { ++line_; }
        }
    }

    /** @return Whether the line is over at once. Otherwise `busy_` says when. */
    bool Sequence::begin(const std::vector<std::string>& words)
    {
        const std::string& first = words[0];
        const auto [least, most] = wordsFor(first);
        if (most == 0)
        {
            const auto& commands = all()[&world()].commands;
            const auto found = commands.find(first);
            if (found == commands.end()) { complain("there is no line that begins with '" + first + "'"); return true; }
            const std::vector<std::string> rest(words.begin() + 1, words.end());
            Command command = found->second;
            if (command(*this, rest, true, 0.0f)) { return true; }
            busy_ = Busy{[this, command, rest](float elapsed) { return command(*this, rest, false, elapsed); }};
            return false;
        }
        if (words.size() < least || words.size() > most) { return true; }  // Said when the scene began.
        const auto after = [&](float seconds, std::function<void(float)> each = {}) {
            if (!(seconds > 0.0f)) { if (each) { each(1.0f); } return true; }
            busy_ = Busy{[seconds, each, passed = 0.0f](float elapsed) mutable {
                passed += elapsed;
                if (each) { each(std::min(passed / seconds, 1.0f)); }
                return passed >= seconds;
            }, each ? std::function<void()>{[each] { each(1.0f); }} : std::function<void()>{}};
            return false;
        };
        if (first == "wait" && words.size() == 2) { return after(number(words[1]).value_or(0.0f)); }
        if (first == "wait")
        {
            if (isSaid(world(), words[2])) { return true; }
            busy_ = Busy{[this, name = words[2]](float) { return isSaid(world(), name); }};
            return false;
        }
        if (first == "signal") { signal(world(), words[1]); return true; }
        if (first == "enable" || first == "disable") { if (Entity* one = named(words[1])) { one->setEnabled(first == "enable"); } return true; }
        if (first == "move" || first == "turn")
        {
            Entity* one = named(words[1]);
            const Entity* other = named(words[3]);
            if (one == nullptr || other == nullptr) { return true; }
            const Studio::WorldTransform from = one->transform().world(), to = other->transform().world();
            const bool moves = first == "move";
            const EntityHandle handle = one->handle();
            return after(words.size() == 6 ? number(words[5]).value_or(0.0f) : 0.0f, [this, handle, from, to, moves](float share) {
                Entity* moved = world().find(handle);
                if (moved == nullptr) { return; }
                const float t = soft(share);
                if (moves) { moved->transform().setWorldPosition(from.position + (to.position - from.position) * t); }
                // As the world sees it; what is above it is taken to stand still meanwhile.
                const Quaternion above = moved->parent() != nullptr ? moved->parent()->transform().world().rotation : Quaternion{};
                moved->transform().rotation = normalizeRotation(combine(Studio::slerp(from.rotation, to.rotation, t), Quaternion{-above.x, -above.y, -above.z, above.w}));
            });
        }
        if (first == "camera")
        {
            Entity* one = named(words[1]);
            Camera* wanted = one != nullptr ? one->get<Camera>() : nullptr;
            if (wanted == nullptr) { if (one != nullptr) { complain("'" + words[1] + "' has no Camera"); } return true; }
            world().each<Camera>([&](Camera& camera) { camera.isPrimary = &camera == wanted; });
            return true;
        }
        if (first == "play")
        {
            Entity* one = named(words[1]);
            ModelAnimation* animation = one != nullptr ? one->get<ModelAnimation>() : nullptr;
            if (animation == nullptr) { if (one != nullptr) { complain("'" + words[1] + "' has no Model Animation"); } return true; }
            const bool once = words.size() == 4 && words[3] == "once";
            animation->play(words[2], !once);
            if (!once) { return true; }
            const EntityHandle handle = one->handle();
            busy_ = Busy{[this, handle](float) {
                const Entity* played = world().find(handle);
                const ModelAnimation* now = played != nullptr ? played->get<ModelAnimation>() : nullptr;
                return now == nullptr || now->isDone() || now->duration() <= 0.0f;
            }};
            return false;
        }
        if (first == "sound" || first == "silence")
        {
            Entity* one = named(words[1]);
            AudioSource* source = one != nullptr ? one->get<AudioSource>() : nullptr;
            if (source == nullptr) { if (one != nullptr) { complain("'" + words[1] + "' has no Audio Source"); } return true; }
            if (first == "sound") { source->play(); } else { source->stop(); }
            return true;
        }
        const auto write = [this](const std::string& name, const std::string& text) {
            Entity* one = world().find(name);
            Text* shown = one != nullptr ? one->get<Text>() : nullptr;
            if (shown != nullptr) { shown->text = text; }
            return shown != nullptr;
        };
        if (first == "text") { if (!write(words[1], words[2])) { complain("'" + words[1] + "' is no entity with a Text"); } return true; }
        if (first == "say")
        {
            const std::optional<float> said = words.size() > 3 ? number(words[3]) : std::nullopt;
            const std::string& voice = words.size() == 5 ? words[4] : words.size() == 4 && !said ? words[3] : std::string{};
            if (!voice.empty()) { if (Entity* one = named(voice)) { if (AudioSource* source = one->get<AudioSource>()) { source->play(); } } }
            (void)write("Subtitle", words[1].empty() ? words[2] : words[1] + ": " + words[2]);
            const float seconds = said.value_or(1.0f + 0.06f * static_cast<float>(words[2].size()));
            busy_ = Busy{[this, write, seconds, passed = 0.0f](float elapsed) mutable {
                passed += elapsed;
                if (passed < seconds && !skipped_) { return false; }
                (void)write("Subtitle", "");
                return true;
            }};
            return false;
        }
        if (first == "fade")
        {
            const bool out = words[1] == "out";
            return after(words.size() == 3 ? number(words[2]).value_or(0.0f) : 0.5f, [this, out](float share) { world().setCurtain(out ? share : 1.0f - share); });
        }
        if (first == "scene") { world().loadScene(words[1], words.size() == 3 ? number(words[2]).value_or(0.0f) : 0.0f); line_ = lines_.size(); return true; }
        if (first == "set")
        {
            const std::optional<float> value = number(words[2]);
            world().progress().set(words[1], value ? Studio::JsonValue{static_cast<double>(*value)} : words[2] == "true" || words[2] == "false" ? Studio::JsonValue{words[2] == "true"} : Studio::JsonValue{words[2]});
            return true;
        }
        if (first == "if" || first == "unless")
        {
            const Progress& progress = world().progress();
            bool holds = false;
            if (words.size() == 4) { const Studio::JsonValue& value = progress.value(words[1]); holds = value.getType() == Studio::JsonType::Boolean ? value.asBoolean() : value.getType() == Studio::JsonType::Number ? value.asNumber() != 0.0 : value.getType() == Studio::JsonType::String && !value.asString().empty(); }
            else
            {
                const std::optional<float> wanted = number(words[3]);
                holds = wanted ? progress.has(words[1]) && progress.number(words[1]) == static_cast<double>(*wanted) : words[3] == "true" || words[3] == "false" ? progress.flag(words[1]) == (words[3] == "true") : progress.text(words[1]) == words[3];
            }
            if (holds != (first == "if")) { return true; }
            run(words.back());
            return false;
        }
        if (first == "goto") { run(words[1]); return false; }
        if (first == "speed") { world().setTimeScale(number(words[1]).value_or(1.0f)); return true; }
        if (first == "save") { if (const std::string why = world().progress().save(); !why.empty()) { complain("not saved: " + why); } return true; }
        if (first == "stop") { line_ = lines_.size(); return false; }
        return true;  // A label.
    }

    void Trigger::onCollisionEnter(const Collision& collision)
    {
        if (!tag.empty())
        {
            const Tags* tags = collision.other.get<Tags>();
            if (tags == nullptr || !tags->has(tag)) { return; }
        }
        ++inside_;
        if (!signal.empty()) { Sequence::signal(world(), signal); }
    }

    void Trigger::onCollisionExit(const Collision& collision)
    {
        if (!tag.empty())
        {
            const Tags* tags = collision.other.get<Tags>();
            if (tags == nullptr || !tags->has(tag)) { return; }
        }
        inside_ = std::max(inside_ - 1, 0);
        if (inside_ == 0 && !once && !signal.empty()) { Sequence::withdraw(world(), signal); }
    }
}
