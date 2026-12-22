// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/GameProfile.hpp"
#include "TestHarness.hpp"

using namespace CNA::Studio;

namespace
{
    JsonValue read(const std::string& text) { return Json::parse(text).value; }
}

CNA_STUDIO_TEST(AProfileKeepsTheNewestFramesAndAveragesBehaviours)
{
    GameProfile profile;
    const std::uint64_t before = profile.revision();
    profile.add(read(R"({"framesPerSecond":60})"));
    CNA_STUDIO_EXPECT(profile.frames().empty() && profile.revision() == before);

    profile.add(read(R"({"frames":[[1,2,0,3,0.5,20],[1,0,0,3,0,20],["x",1],[3,0,0,0,0,10]],
                         "behaviours":[{"type":"A.Cheap","milliseconds":0.3,"calls":3},{"type":"A.Dear","milliseconds":6,"calls":30}]})"));
    CNA_STUDIO_EXPECT_EQ(profile.frames().size(), std::size_t{3});
    CNA_STUDIO_EXPECT(profile.frames().front().work() == 6.5f && profile.frames().front().parts[FrameCost::Drawing] == 3.0f);
    CNA_STUDIO_EXPECT(profile.framesPerSecond() > 59.9 && profile.framesPerSecond() < 60.1);
    CNA_STUDIO_EXPECT(profile.behaviours().size() == 2 && profile.behaviours()[0].type == "A.Dear" && profile.behaviours()[0].milliseconds == 2.0 && profile.behaviours()[0].calls == 10.0);

    // What is gone from the newest reports is gone from the averages.
    for (std::size_t i = 0; i < GameProfile::kFrames; ++i) { profile.add(read(R"({"frames":[[-1,0,0,1,0,10]],"behaviours":[]})")); }
    CNA_STUDIO_EXPECT_EQ(profile.frames().size(), GameProfile::kFrames);
    CNA_STUDIO_EXPECT(profile.frames().back().parts[FrameCost::Behaviours] == 0.0f && profile.behaviours().empty());
    profile.clear();
    CNA_STUDIO_EXPECT(profile.frames().empty() && profile.framesPerSecond() == 0.0);
}
