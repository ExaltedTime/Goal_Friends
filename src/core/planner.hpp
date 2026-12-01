// The planner: a free canvas of blocks. A block is the basic cell: it has a title, a type (project, place or time of day),
// a colour, a list of items (every item is a real task) and any number of child blocks nested inside it. Blocks can be
// joined by plain arrows. Pure data; the operations live in game.hpp because items create and complete real tasks.
#pragma once
#include <string>
#include <vector>

namespace gf {

enum class BlockKind { Project, Place, Time };
constexpr int kBlockColors = 8;

struct Block {
    int id = 0;
    BlockKind kind = BlockKind::Project;
    std::string title;
    int color = 0;        // index into the UI palette, 0 .. kBlockColors-1 (used when rgb < 0)
    int rgb = -1;         // a colour of your own as 0xRRGGBB, or -1 to use the palette entry
    std::vector<std::string> tags;   // free-form labels, lowercase, no duplicates
    float x = 0, y = 0;   // top-left: world coordinates for a top-level block, else relative to the parent's block area
    float w = 260;        // width; the height always fits the content
    int parent = -1;      // id of the block this one is nested in, or -1
    std::vector<int> items;  // task ids, in order
};

struct Link { int from = 0, to = 0; };  // a plain arrow between two blocks

struct Planner {
    std::vector<Block> blocks;  // order = drawing order (later = on top)
    std::vector<Link> links;
    int nextId = 1;
};

const char* blockKindName(BlockKind k);

}  // namespace gf
