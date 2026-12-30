#include <gtest/gtest.h>

#include "design.hpp"
#include "router/sexpr.hpp"

using namespace router;

TEST(Sexpr, HandlesBareQuoteDeclarationAndQuotedTokens) {
    const Node n = parse_sexpr("(pcb a (parser (string_quote \")) (net \"Net-(R1 Pad)\" (pins R1-1)))");
    EXPECT_EQ(n.get("net").at(1), "Net-(R1 Pad)");
    EXPECT_EQ(n.get("parser").get("string_quote").at(1), "\"");
}

TEST(Sexpr, ReportsTheLineOfAnError) {
    for (const char* bad : {"(a\n(b)", "(a))", "(a \"b)", "a b", ""}) EXPECT_THROW(parse_sexpr(bad), ParseError) << bad;
    try {
        parse_sexpr("(a\n(b 1x))").get("b").number(1);
        FAIL();
    } catch (const ParseError& e) {
        EXPECT_STREQ(e.what(), "line 2: expected a number, got '1x'");
    }
}

TEST(Sexpr, QuotesOnlyWhenNeeded) {
    EXPECT_EQ(quoted("GND"), "GND");
    EXPECT_EQ(quoted("Net-(R1)"), "\"Net-(R1)\"");
    EXPECT_EQ(quoted(""), "\"\"");
}

TEST(Dsn, ReadsRulesAndConnections) {
    Design d;
    d.pins = {{1000, 1000, "A"}, {5000, 1000, "A"}, {9000, 1000, "A"}, {1000, 5000, "B"}};
    const Board b = d.board();
    EXPECT_EQ(b.pads.size(), 4u);
    EXPECT_EQ(b.connections(), 2);
    EXPECT_DOUBLE_EQ(b.classes[0].width, 200);
    EXPECT_DOUBLE_EQ(b.classes[0].clearance, 200);  // not the smd_smd value
    EXPECT_DOUBLE_EQ(b.vias[0].diameter, 600);
}

TEST(Dsn, BackSidePartsAreMirroredThenRotated) {
    const Board b = read_dsn(R"((pcb t (resolution um 10) (unit um)
        (structure (layer F (type signal)) (layer B (type signal)) (boundary (rect pcb 0 0 9000 9000)) (via V) (rule (width 200) (clearance 200)))
        (placement (component I (place U1 5000 5000 back 90)))
        (library (image I (pin P 1 1000 200)) (padstack P (shape (rect F -100 -50 100 50))) (padstack V (shape (circle F 600)) (shape (circle B 600))))
        (network (net N (pins U1-1)))))");
    ASSERT_EQ(b.pads[0].copper.size(), 1u);
    EXPECT_EQ(b.pads[0].copper[0].layer, 1);
    const Box box = b.pads[0].copper[0].shape.bounds();
    EXPECT_NEAR(box.lo.x, 4750, 1e-6);
    EXPECT_NEAR(box.hi.x, 4850, 1e-6);
    EXPECT_NEAR(box.lo.y, 3900, 1e-6);
    EXPECT_NEAR(box.hi.y, 4100, 1e-6);
}

TEST(Dsn, RejectsBrokenReferences) {
    Design d;
    d.pins = {{1000, 1000, "A"}};
    std::string text = d.text();
    text.replace(text.find("P0-1"), 4, "P9-1");
    EXPECT_THROW(read_dsn(text), ParseError);
    EXPECT_THROW(read_dsn("(session x)"), ParseError);
}

TEST(Dsn, PowerLayerIsReservedOnlyWhenItCarriesAPlane) {
    Design d;
    d.layers = {"signal", "power"};
    d.pins = {{1000, 1000, "A"}, {5000, 1000, "A"}};
    EXPECT_TRUE(d.board().layers[1].routable);
    d.structure = "(plane A (polygon L1 0 0 0 9000 0 9000 9000 0 9000))\n";
    EXPECT_FALSE(d.board().layers[1].routable);
    EXPECT_EQ(d.board().planes.size(), 1u);
}
