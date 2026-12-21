#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/explanation.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Localized terms of one contemplated action. Opening this review never submits a command.
struct ActionReview {
    std::string action_id;
    std::uint64_t revision = 0;
    std::string caption;
    std::string step;
    std::string heading;
    std::string subtitle;
    std::string subject_label;
    std::string initials;
    std::string subject;
    std::string subject_detail;
    std::string subject_house;
    std::string criterion_one;
    std::string criterion_two;
    bool check_first = true;
    bool check_second = true;
    std::string note;
    Explanation cost;
    std::string treasury;
    std::string remaining;
    std::string back_label;
    std::string confirm_label;  ///< Verb only. The button and the breakdown share cost.value.
    std::optional<Explanation> unavailable;
};

struct ActionRequest {
    std::uint64_t serial = 0;
    std::uint64_t revision = 0;
    std::string action_id;
    [[nodiscard]] bool operator==(const ActionRequest&) const = default;
};

/// Supplied by the command owner after success. No amounts are inferred from the preview.
struct ActionReceipt {
    std::string title;
    std::string summary;
    std::string money;
    std::string detail;
};

class ActionFeedback {
public:
    enum class Mode { Hidden, Review, Submitting, Receipt };
    using Handler = std::function<void(ActionRequest)>;
    using Closed = std::function<void(bool completed)>;

    [[nodiscard]] static core::Result<std::unique_ptr<ActionFeedback>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~ActionFeedback();
    void set_handler(Handler handler);
    void set_closed_handler(Closed handler);
    /// A pending request and a receipt each need a resolution before another review can replace them.
    bool show(ActionReview review);
    bool accept(const ActionRequest& request, const ActionReceipt& receipt);
    bool reject(const ActionRequest& request, Explanation reason);
    void close();
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit ActionFeedback(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
