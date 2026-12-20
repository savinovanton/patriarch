#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/marriage_snapshot.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

enum class MarriageAvailability { All, Available, Unavailable };
enum class MarriageOrder { Benefit, Relations, Age };

struct MarriageFilters {
    std::string search;
    std::string faith;
    MarriageAvailability availability = MarriageAvailability::All;
    MarriageOrder order = MarriageOrder::Benefit;
    [[nodiscard]] bool operator==(const MarriageFilters&) const = default;
};

enum class MarriageSearchAction { Back, Tree, Discuss };

/// Board 04. Filtering delegates to the game so sorting, eligibility and names use
/// the same rules as negotiation validation. Selection survives sorting by id.
class MarriageSearch {
public:
    using Query = std::function<CandidateListView(FamilyId, const MarriageFilters&)>;
    using Handler = std::function<void(MarriageSearchAction, FamilyId member, FamilyId match)>;

    [[nodiscard]] static core::Result<std::unique_ptr<MarriageSearch>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~MarriageSearch();
    void set_query(Query query);
    void set_handler(Handler handler);
    bool open(FamilyId member);
    /// Show the same search after returning from terms, or refresh from a new immutable snapshot.
    bool refresh();
    void hide();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] FamilyId member() const;
    [[nodiscard]] FamilyId selected() const;
    [[nodiscard]] const MarriageFilters& filters() const;
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit MarriageSearch(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
