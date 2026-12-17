#pragma once

#include "pat/ui/family_tree_snapshot.hpp"

#include <vector>

namespace pat::ui {

inline constexpr int kFamilyCardWidth = 238;
inline constexpr int kFamilyCardHeight = 114;

struct FamilyTreeFilter {
    bool living_only = false;
    FamilyId branch;  ///< Invalid means the whole tree; a branch includes descendants and their spouses.
    std::vector<FamilyId> collapsed;  ///< Keep these people, hide their descendants.
};

struct FamilyNode {
    FamilyId id;
    int x = 0;
    int y = 0;
    bool has_children = false;  ///< Includes children hidden by the current filters.
    [[nodiscard]] bool operator==(const FamilyNode&) const = default;
};

struct FamilyLine {
    int x1 = 0;
    int y1 = 0;
    int x2 = 0;
    int y2 = 0;
    bool spouses = false;
    [[nodiscard]] bool operator==(const FamilyLine&) const = default;
};

struct FamilyLayout {
    int width = 0;
    int height = 0;
    std::vector<FamilyNode> nodes;
    std::vector<FamilyLine> lines;
    [[nodiscard]] bool operator==(const FamilyLayout&) const = default;
};

/// Pure integer layout, independent of input order. Coordinates are card top-lefts in logical pixels.
/// The UI pans/clips the resulting canvas. Missing relatives and cyclic parent links are tolerated;
/// cycle-breaking edges are omitted. No recursive traversal is used, including for large families.
[[nodiscard]] FamilyLayout layout_family_tree(const FamilyTreeSnapshot& tree, const FamilyTreeFilter& filter);

}  // namespace pat::ui
