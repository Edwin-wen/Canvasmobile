/*
 * scene 解析器宿主机单测（不依赖 Skia，可直接用 clang++ 编译运行）：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src -IcppCore/canvasCore/third_party \
 *       cppCore/canvasCore/tests/scene_test.cpp cppCore/canvasCore/src/scene.cpp \
 *       -o /tmp/scene_test && /tmp/scene_test
 */
#include <cstdio>
#include <string>

#include "scene.h"

namespace {

int g_failed = 0;

void Expect(bool condition, const char *message) {
    if (!condition) {
        std::printf("FAIL: %s\n", message);
        ++g_failed;
    }
}

void TestColors() {
    skc::Color color = 0;
    Expect(skc::ParseColor("#FFFF0000", 9, &color) && color == 0xFFFF0000, "8-digit color");
    Expect(skc::ParseColor("#00FF00", 7, &color) && color == 0xFF00FF00, "6-digit color");
    Expect(skc::ParseColor("#F00", 4, &color) && color == 0xFFFF0000, "3-digit color");
    Expect(!skc::ParseColor("#GG0000", 7, &color), "invalid hex rejected");
    Expect(!skc::ParseColor("", 0, &color), "empty color rejected");
}

void TestClearScene() {
    skc::Scene scene;
    const bool ok = skc::ParseScene(R"({"ops":[{"op":"clear","color":"#FFFF0000"}]})", &scene);
    Expect(ok, "clear scene parses");
    Expect(scene.ops.size() == 1, "clear scene has one op");
    Expect(scene.ops[0].type == skc::OpType::kClear, "clear op type");
    Expect(scene.ops[0].color == 0xFFFF0000, "clear op color");
}

void TestShapeScene() {
    skc::Scene scene;
    const bool ok = skc::ParseScene(
        R"({"ops":[{"op":"clear","color":"#FF000000"},)"
        R"({"op":"rect","x":10,"y":20.5,"w":30,"h":40,"color":"#FF23D3FD"},)"
        R"({"op":"line","x1":0,"y1":0,"x2":100,"y2":100,"width":2,"color":"#80000000"}]})",
        &scene);
    Expect(ok, "shape scene parses");
    Expect(scene.ops.size() == 3, "shape scene has three ops");
    Expect(scene.ops[1].type == skc::OpType::kFillRect && scene.ops[1].rect.y == 20.5f, "rect fields");
    Expect(scene.ops[2].type == skc::OpType::kStrokeLine && scene.ops[2].line.width == 2.0f,
           "line fields");
}

void TestRejectsInvalid() {
    skc::Scene scene;
    Expect(!skc::ParseScene("", &scene), "empty rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"clear","color":"#FFFF0000"})", &scene),
           "truncated json rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"clear","color":"red"}]})", &scene),
           "bad color rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"rect","x":1,"y":2,"w":3,"color":"#FFFF0000"}]})",
                            &scene),
           "rect without h rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"unknown","color":"#FFFF0000"}]})", &scene),
           "unknown op rejected");
    Expect(skc::ParseScene(R"({"ops":[]})", &scene), "empty ops is a valid scene");
    Expect(!skc::ParseScene(R"({"foo":1})", &scene), "missing ops rejected");
}

/** 3D op：cube 的 6 个面颜色顺序固定 [+X,-X,+Y,-Y,+Z,-Z] */
void TestCubeScene() {
    skc::Scene scene;
    const bool ok = skc::ParseScene(
        R"({"ops":[{"op":"clear","color":"#FF101418"},)"
        R"({"op":"cube","x":0,"y":0.5,"z":-1,"size":2,"colors":)"
        R"(["#FF000001","#FF000002","#FF000003","#FF000004","#FF000005","#FF000006"]}]})",
        &scene);
    Expect(ok, "cube scene parses");
    Expect(scene.ops.size() == 2, "cube scene has two ops");
    const skc::Op &cube = scene.ops[1];
    Expect(cube.type == skc::OpType::kCube, "cube op type");
    Expect(cube.cube.size == 2.0f, "cube size");
    Expect(cube.cube.y == 0.5f && cube.cube.z == -1.0f, "cube center");
    Expect(cube.cube.colors[0] == 0xFF000001u && cube.cube.colors[5] == 0xFF000006u,
           "cube face colors keep order");
    Expect(scene.has3D(), "cube scene has3D");
}

/** 3D op：axes 负半轴颜色缺省为 40% alpha */
void TestAxesScene() {
    skc::Scene scene;
    const bool ok = skc::ParseScene(
        R"({"ops":[{"op":"axes","x":0,"y":0,"z":0,"length":1.7,"negativeLength":1.2,)"
        R"("colors":["#FFFF453A","#FF32D74B","#FF0A84FF"]}]})",
        &scene);
    Expect(ok, "axes scene parses");
    const skc::Op &axes = scene.ops[0];
    Expect(axes.type == skc::OpType::kAxes, "axes op type");
    Expect(axes.axes.length == 1.7f && axes.axes.negativeLength == 1.2f, "axes lengths");
    Expect(axes.axes.negativeColors[0] == 0x66FF453Au, "axes default negative color");
    Expect(scene.has3D(), "axes scene has3D");

    skc::Scene with_negative;
    Expect(skc::ParseScene(
               R"({"ops":[{"op":"axes","length":1,"colors":["#FF000001","#FF000002","#FF000003"],)"
               R"("negativeColors":["#FF100001","#FF100002","#FF100003"]}]})",
               &with_negative),
           "axes with explicit negative colors parses");
    Expect(with_negative.ops[0].axes.negativeColors[1] == 0xFF100002u,
           "axes explicit negative colors");
}

void TestRejectsInvalid3D() {
    skc::Scene scene;
    Expect(!skc::ParseScene(R"({"ops":[{"op":"cube","x":0,"y":0,"z":0,"size":2,)"
                            R"("colors":["#F00","#0F0","#00F","#FF0","#F0F"]}]})",
                            &scene),
           "cube with 5 colors rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"cube",)"
                            R"("colors":["#F00","#0F0","#00F","#FF0","#F0F","#0FF"]}]})",
                            &scene),
           "cube without size rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"cube","size":0,)"
                            R"("colors":["#F00","#0F0","#00F","#FF0","#F0F","#0FF"]}]})",
                            &scene),
           "cube with zero size rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"cube","size":2,)"
                            R"("colors":["#F00","#0F0","#00F","#FF0","#F0F","#GGG"]}]})",
                            &scene),
           "cube with bad color rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"axes","colors":["#F00","#0F0","#00F"]}]})",
                            &scene),
           "axes without length rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"axes","length":1,"colors":["#F00","#0F0"]}]})",
                            &scene),
           "axes with 2 colors rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"axes","length":1,")"
                            R"("colors":["#F00","#0F0","#00F"],"negativeLength":-1}]})",
                            &scene),
           "axes with negative length rejected");
    Expect(!skc::ParseScene(R"({"ops":[{"op":"axes","length":1,)"
                            R"("colors":["#F00","#0F0","#00F"],)"
                            R"("negativeColors":["#F00","#0F0"]}]})",
                            &scene),
           "axes with 2 negative colors rejected");
}

/** 解析失败必须保持上一帧：out 不被改写 */
void TestKeepsPreviousSceneOnFailure() {
    skc::Scene scene;
    Expect(skc::ParseScene(R"({"ops":[{"op":"clear","color":"#FF000000"}]})", &scene), "seed scene");
    const size_t before = scene.ops.size();
    Expect(!skc::ParseScene("not json", &scene), "garbage rejected");
    Expect(scene.ops.size() == before && scene.ops[0].color == 0xFF000000, "scene preserved");
}

} // namespace

int main() {
    TestColors();
    TestClearScene();
    TestShapeScene();
    TestCubeScene();
    TestAxesScene();
    TestRejectsInvalid3D();
    TestRejectsInvalid();
    TestKeepsPreviousSceneOnFailure();
    if (g_failed == 0) {
        std::printf("all scene tests passed\n");
        return 0;
    }
    std::printf("%d test(s) failed\n", g_failed);
    return 1;
}