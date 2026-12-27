#include "pat/ui/pause_menu.hpp"

#include "pat/core/utf8.hpp"
#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {

namespace {

using loc::Arg;

struct PauseSlot {
    int index = -1;
    std::string title;
    std::string detail;
    std::string badge;
    bool selected = false;
    bool enabled = false;
};

bool writable(const MenuSave& slot) {
    return slot.kind == MenuSaveKind::Manual && slot.can_load() && !slot.id.empty() &&
           !slot.id.starts_with('_');
}

}  // namespace

bool valid_save_name(std::string_view name) noexcept {
    if (name.empty()) {
        return false;
    }
    std::size_t count = 0;
    while (!name.empty()) {
        const auto size = core::utf8_sequence_length(name);
        if (size == 0 || ++count > 64) {
            return false;
        }
        const auto c = static_cast<unsigned char>(name.front());
        if (c < 0x20 || c == 0x7f || (c == 0xc2 && static_cast<unsigned char>(name[1]) < 0xa0)) {
            return false;
        }
        if (count == 1 || size == name.size()) {
            const auto cp = name.substr(0, size);
            if (cp == " " || cp == "\u00a0" || cp == "\u1680" || (cp >= "\u2000" && cp <= "\u200a") ||
                cp == "\u2028" || cp == "\u2029" || cp == "\u202f" || cp == "\u205f" || cp == "\u3000") {
                return false;
            }
        }
        name.remove_prefix(size);
    }
    return true;
}

struct PauseMenu::Impl : detail::ReviewSheet {
    PauseSnapshot snapshot;
    PauseActions actions;
    std::vector<PauseSlot> slots;
    int selected = -1;
    bool empty_list = true;
    bool can_restore = false;
    bool quitting = false;
    bool before_exit = false;
    bool overwriting = false;
    int rev = 0;
    std::string focus;
    std::string confirmed_id;

    // The text control handles keys before the document's bubbling navigation callback.
    struct InputKeys : Rml::EventListener {
        Impl* owner = nullptr;
        void ProcessEvent(Rml::Event& event) override {
            const auto* target = event.GetTargetElement();
            if (target && target->GetId() == "save-name") {
                owner->navigate(event);
            }
        }
    } input_keys;

    ~Impl() {
        if (input_keys.owner) {
            if (auto* doc = document()) {
                doc->RemoveEventListener(Rml::EventId::Keydown, &input_keys, true);
            }
        }
        unload();
    }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto slot = ctor.RegisterStruct<PauseSlot>()) {
            slot.RegisterMember("index", &PauseSlot::index);
            slot.RegisterMember("title", &PauseSlot::title);
            slot.RegisterMember("detail", &PauseSlot::detail);
            slot.RegisterMember("badge", &PauseSlot::badge);
            slot.RegisterMember("selected", &PauseSlot::selected);
            slot.RegisterMember("enabled", &PauseSlot::enabled);
        }
        ctor.RegisterArray<std::vector<PauseSlot>>();
        ctor.Bind("slots", &slots);
        ctor.Bind("empty_list", &empty_list);
        ctor.Bind("can_restore", &can_restore);
        ctor.Bind("quitting", &quitting);
        ctor.Bind("before_exit", &before_exit);
        ctor.Bind("overwriting", &overwriting);
        ctor.Bind("rev", &rev);
        ctor.RegisterTransformFunc("pause_tr", [strings = loc](const Rml::VariantList& args) -> Rml::Variant {
            return Rml::Variant(args.size() > 1 ? strings->format(args[1].Get<Rml::String>())
                                                : std::string{});
        });
        ctor.BindEventCallback("pick",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty()) {
                                       pick(args.front().Get<int>());
                                   }
                               });
        ctor.BindEventCallback("edit",
                               [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                                   edit(event.GetParameter<Rml::String>("value", Rml::String{}), true);
                               });
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
    }

    [[nodiscard]] const MenuSave* slot_at(int index) const {
        const auto& saves = snapshot.catalog.saves;
        return index >= 0 && static_cast<std::size_t>(index) < saves.size()
                   ? &saves[static_cast<std::size_t>(index)]
                   : nullptr;
    }

    [[nodiscard]] bool matches_save_scenario(std::size_t index) const {
        return index >= snapshot.same_save_scenario.size() || snapshot.same_save_scenario[index];
    }

    [[nodiscard]] bool can_overwrite(int index) const {
        const auto* slot = slot_at(index);
        return slot && matches_save_scenario(static_cast<std::size_t>(index)) && writable(*slot);
    }

    [[nodiscard]] std::string kind(MenuSaveKind type, bool compact) const {
        switch (type) {
            case MenuSaveKind::Manual:
                return loc->format(compact ? "ui.pause.manual" : "ui.menu.kind.manual");
            case MenuSaveKind::Auto:
                return loc->format(compact ? "ui.pause.auto" : "ui.menu.kind.auto");
            case MenuSaveKind::Quick:
                return loc->format(compact ? "ui.pause.quick" : "ui.menu.kind.quick");
            case MenuSaveKind::AutoExit:
                return loc->format(compact ? "ui.pause.autoexit" : "ui.menu.kind.autoexit");
        }
        return {};
    }

    [[nodiscard]] std::string title(const MenuSave& save) const {
        return save.name.empty() ? kind(save.kind, false) : save.name;
    }

    void refresh_rows() {
        const bool loading = page == "load";
        const auto& saves = snapshot.catalog.saves;
        slots.clear();
        empty_list = saves.empty();
        const auto* chosen = slot_at(selected);
        can_restore = loading && chosen && chosen->can_load();
        overwriting = !loading && can_overwrite(selected);
        if (empty_list || (!loading && page != "save")) {
            return;
        }
        const auto badge = loc->format("ui.pause.selected");
        if (!loading) {
            slots.push_back({-1,
                             loc->format("ui.pause.new_slot"),
                             loc->format("ui.pause.new_detail"),
                             selected == -1 ? badge : std::string{},
                             selected == -1,
                             true});
        }
        for (std::size_t i = 0; i < saves.size(); ++i) {
            if (!loading && !matches_save_scenario(i)) {
                continue;
            }
            const MenuSave& save = saves[i];
            PauseSlot row;
            row.index = static_cast<int>(i);
            row.title = title(save);
            row.selected = row.index == selected;
            row.enabled = loading ? save.can_load() : writable(save);
            const auto label = kind(save.kind, true);
            row.badge = row.selected ? badge : upper_text(label);
            if (save.can_load()) {
                row.detail = loc->format(loading ? "ui.pause.load_detail" : "ui.pause.save_detail",
                                         {Arg("kind", label), Arg("date", save.date)});
            } else if (save.corrupt) {
                row.detail = loc->format("ui.menu.load.corrupt");
            } else {
                row.detail =
                    loc->format(save.foreign_content ? "ui.menu.load.foreign" : "ui.menu.load.newer");
            }
            slots.push_back(std::move(row));
        }
        if (!loading && slots.size() == 1) {
            slots.clear();
            empty_list = true;
        }
    }

    void refresh() {
        refresh_rows();
        const auto* chosen = slot_at(selected);
        const auto& current = snapshot.current;
        const auto* last = snapshot.catalog.latest_compatible();
        const auto* preview = page == "load" ? chosen : &current;
        const auto unknown = loc->format("ui.menu.load.unknown");
        fields["context_line"] = snapshot.context.empty() ? current.date : snapshot.context;
        fields["last_save"] = loc->format("ui.pause.no_save");
        if (last) {
            const auto label = title(*last);
            fields["last_save"] =
                last->date.empty() || label.ends_with(last->date)
                    ? label
                    : loc->format("ui.pause.latest", {Arg("name", label), Arg("date", last->date)});
        }
        fields["last_date"] = last ? last->date : loc->format("ui.pause.no_save");
        fields["house"] = preview && !preview->house_gen.empty() && preview->house_gen != unknown
                              ? loc->format("ui.menu.load.summary.house", {Arg("house", preview->house_gen)})
                              : unknown;
        fields["monogram"] =
            preview && preview->house != unknown ? house_initial(preview->house) : std::string{};
        fields["date"] = preview ? preview->date : unknown;
        fields["head"] = preview ? preview->head : unknown;
        fields["treasury"] = preview ? preview->treasury : unknown;
        fields["goal"] = snapshot.goal.empty() ? unknown : snapshot.goal;
        fields["previous_name"] = chosen ? title(*chosen) : std::string{};
        fields["previous_date"] = chosen ? chosen->date : std::string{};
        if (busy) {
            fields["submit_label"] = loc->format("ui.pause.saving");
        } else if (fields["status"] == "done") {
            fields["submit_label"] = loc->format("ui.pause.resume_game");
        } else {
            fields["submit_label"] = loc->format(overwriting ? "ui.pause.replace" : "ui.pause.submit");
        }
        model.DirtyAllVariables();
    }

    void feedback(const char* status, std::string heading = {}, std::string body = {}) {
        fields["status"] = status;
        fields["toast_title"] = std::move(heading);
        fields["toast_body"] = std::move(body);
    }

    void show(const std::string& next, std::string target) {
        page = next;
        focus = std::move(target);
        feedback("idle");
        refresh();
        present(next);
    }

    void leave(const std::function<void()>& action) {
        if (action) {
            focus.clear();
            present({});
            action();
        }
    }

    void pause() {
        before_exit = false;
        quitting = false;
        selected = -1;
        show("pause", "resume");
    }

    void open_load(std::string error) {
        const auto& catalog = snapshot.catalog;
        const auto* latest = catalog.latest_compatible();
        selected = latest ? static_cast<int>(latest - catalog.saves.data()) : -1;
        show("load", latest ? "load-slot-" + std::to_string(selected) : "load-back");
        if (!error.empty()) {
            feedback("error", loc->format("ui.pause.load_error"), std::move(error));
            model.DirtyAllVariables();
        }
    }

    void open_save(bool for_exit) {
        before_exit = for_exit;
        selected = -1;
        fields["save_name"] = snapshot.current.name;
        show("save", "save-name");
    }

    void pick(int index) {
        if (busy || (page != "save" && page != "load")) {
            return;
        }
        const auto* slot = slot_at(index);
        if (page == "load") {
            if (!slot || !slot->can_load()) {
                return;
            }
        } else {
            if (index != -1 && !can_overwrite(index)) {
                return;
            }
            fields["save_name"] = slot ? slot->name : snapshot.current.name;
        }
        selected = index;
        feedback("idle");
        focus = page == "load" ? "load-slot-" + std::to_string(index) : "save-name";
        refresh();
    }

    void edit(std::string value, bool from_input = false) {
        if (busy || page != "save" || fields["save_name"] == value) {
            return;
        }
        fields["save_name"] = std::move(value);
        // A different name creates a separate file unless it matches another existing slot.
        if (selected != -1) {
            selected = -1;
            refresh_rows();
            model.DirtyVariable("slots");
            model.DirtyVariable("overwriting");
        }
        feedback(fields["save_name"].empty() ? "blank" : "idle");
        fields["submit_label"] = loc->format("ui.pause.submit");
        for (const char* field : {"status", "submit_label", "toast_title", "toast_body"}) {
            model.DirtyVariable(field);
        }
        // Keep the text control's caret and selection intact during typing.
        if (!from_input) {
            model.DirtyVariable("save_name");
        }
    }

    void fail_save(std::string reason) {
        busy = false;
        feedback("error", loc->format("ui.pause.error_title"), std::move(reason));
        focus = "save-name";
        refresh();
    }

    void write(std::string id) {
        if (!actions.save) {
            fail_save(loc->format("ui.pause.error_body"));
            return;
        }
        const auto requested = fields["save_name"];
        busy = true;
        feedback("writing", loc->format("ui.pause.writing_title"), loc->format("ui.pause.writing_body"));
        focus = "submit";
        refresh();
        actions.save(requested, id);
    }

    void submit() {
        if (fields["status"] == "done") {
            leave(actions.resume);
            return;
        }
        const auto& requested = fields["save_name"];
        if (!valid_save_name(requested)) {
            feedback("blank", {}, requested.empty() ? std::string{} : loc->format("ui.pause.invalid_name"));
            focus = "save-name";
            refresh();
            return;
        }
        if (selected == -1) {
            // Typing the exact name is subject to the same confirmation as clicking the slot.
            const auto& saves = snapshot.catalog.saves;
            int match = -1;
            for (std::size_t i = 0; i < saves.size(); ++i) {
                if (!matches_save_scenario(i) || saves[i].name != requested) {
                    continue;
                }
                if (match != -1 || !writable(saves[i])) {
                    fail_save(loc->format("ui.pause.protected"));
                    return;
                }
                match = static_cast<int>(i);
            }
            selected = match;
        }
        if (selected == -1) {
            write({});
            return;
        }
        const auto* slot = slot_at(selected);
        if (!can_overwrite(selected) || slot->name != requested) {
            fail_save(loc->format("ui.pause.protected"));
            return;
        }
        confirmed_id = slot->id;
        show("overwrite", "overwrite-back");
    }

    void confirm() {
        const auto* slot = slot_at(selected);
        const bool valid =
            can_overwrite(selected) && slot->id == confirmed_id && slot->name == fields["save_name"];
        show("save", "save-name");
        if (valid) {
            write(confirmed_id);
        } else {
            fail_save(loc->format("ui.pause.protected"));
        }
    }

    void finish(bool success, std::string message) {
        if (!busy) {
            return;
        }
        if (!success) {
            fail_save(message.empty() ? loc->format("ui.pause.error_body") : std::move(message));
            return;
        }
        busy = false;
        if (before_exit) {
            leave(quitting ? actions.quit : actions.main_menu);
            return;
        }
        feedback("done",
                 loc->format("ui.pause.done_title"),
                 message.empty() ? loc->format("ui.pause.done_body", {Arg("name", fields["save_name"])})
                                 : std::move(message));
        focus = "submit";
        refresh();
    }

    void ask_exit(bool quit) {
        if (!busy) {
            quitting = quit;
            before_exit = false;
            show("exit", "stay");
        }
    }

    void back() {
        if (page == "pause") {
            leave(actions.resume);
        } else if (page == "overwrite") {
            show("save", "save-name");
        } else if (page == "save" && before_exit) {
            ask_exit(quitting);
        } else {
            pause();
        }
    }

    void act(std::string_view action) {
        if (busy || page.empty()) {
            return;
        }
        if (action == "back" || action == "escape") {
            back();
        } else if (page == "pause") {
            if (action == "resume") {
                leave(actions.resume);
            } else if (action == "settings") {
                leave(actions.settings);
            } else if (action == "save") {
                open_save(false);
            } else if (action == "load") {
                open_load({});
            } else if (action == "main_menu" || action == "quit") {
                ask_exit(action == "quit");
            }
        } else if (page == "save" && action == "submit") {
            submit();
        } else if (page == "overwrite" && action == "confirm") {
            confirm();
        } else if (page == "load" && action == "restore" && can_restore && actions.load_save) {
            const auto* slot = slot_at(selected);
            if (slot && slot->can_load()) {
                const auto id = slot->id;
                focus.clear();
                present({});
                actions.load_save(id);
            }
        } else if (page == "exit") {
            if (action == "stay") {
                leave(actions.resume);
            } else if (action == "discard") {
                leave(quitting ? actions.quit : actions.main_menu);
            } else if (action == "save_exit") {
                open_save(true);
                submit();
            }
        }
    }

    void move(int delta) {
        if (page == "pause") {
            constexpr std::array<std::string_view, 6> buttons{
                "resume", "save", "load", "settings", "main_menu", "quit"};
            const auto* element = context->GetFocusElement();
            const auto current = element ? element->GetId() : std::string{};
            const auto it = std::ranges::find(buttons, current);
            const auto count = static_cast<int>(buttons.size());
            const auto index =
                it == buttons.end() ? 0 : (static_cast<int>(it - buttons.begin()) + delta + count) % count;
            focus = buttons[static_cast<std::size_t>(index)];
        } else if (page == "load" || page == "save") {
            const int first = page == "save" ? -1 : 0;
            const int last = static_cast<int>(snapshot.catalog.saves.size());
            for (int i = selected + delta; i >= first && i < last; i += delta) {
                const auto* slot = slot_at(i);
                if (i == -1 || (page == "save" ? can_overwrite(i) : slot && slot->can_load())) {
                    pick(i);
                    return;
                }
            }
        }
    }

    void navigate(Rml::Event& event) {
        const auto key = static_cast<Rml::Input::KeyIdentifier>(event.GetParameter<int>("key_identifier", 0));
        if (busy) {
            event.StopPropagation();
        } else if (key == Rml::Input::KI_ESCAPE) {
            event.StopPropagation();
            act("back");
        } else if (key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN) {
            event.StopPropagation();
            move(key == Rml::Input::KI_DOWN ? 1 : -1);
        } else if (key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER) {
            const auto* element = context->GetFocusElement();
            if (element && page == "save" && element->GetId() == "save-name") {
                event.StopPropagation();
                act("submit");
            } else if (element && page == "load" &&
                       element->GetId() == "load-slot-" + std::to_string(selected)) {
                event.StopPropagation();
                act("restore");
            }
        }
    }
};

PauseMenu::PauseMenu(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
PauseMenu::~PauseMenu() = default;

core::Result<std::unique_ptr<PauseMenu>> PauseMenu::create(engine::UiContext& ui,
                                                           const std::filesystem::path& document,
                                                           const std::filesystem::path& icons,
                                                           const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<PauseMenu>>;
    auto m = std::make_unique<Impl>();
    m->fields["icons"] = detail::relative_dir(icons, document);
    m->fields["art"] = detail::relative_dir(icons.parent_path() / "art", document);
    m->fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", document);
    if (!m->load(ui,
                 document,
                 loc,
                 "pause_menu",
                 {"icons",
                  "art",
                  "decor",
                  "house",
                  "context_line",
                  "last_save",
                  "last_date",
                  "date",
                  "head",
                  "treasury",
                  "goal",
                  "save_name",
                  "previous_name",
                  "previous_date",
                  "submit_label",
                  "toast_title",
                  "toast_body",
                  "status",
                  "monogram"},
                 *m)) {
        return Result::err(core::Error{102, "cannot load the pause menu " + document.generic_string()});
    }
    m->input_keys.owner = m.get();
    m->document()->AddEventListener(Rml::EventId::Keydown, &m->input_keys, true);
    return Result::ok(std::unique_ptr<PauseMenu>(new PauseMenu(std::move(m))));
}

void PauseMenu::set_snapshot(const PauseSnapshot& snapshot) {
    auto& m = *impl_;
    m.snapshot = snapshot;
    if (m.page.empty()) {
        return;
    }
    // A refreshed catalogue may reorder or replace its entries. Never keep a pending
    // confirmation or target a different file by the old row index.
    m.selected = -1;
    if (m.page == "overwrite") {
        m.show("save", "save-name");
    } else if (m.page == "load") {
        m.open_load({});
    } else {
        m.refresh();
    }
}

void PauseMenu::set_actions(PauseActions actions) {
    impl_->actions = std::move(actions);
}

void PauseMenu::open() {
    if (!saving()) {
        impl_->pause();
    }
}

void PauseMenu::open_load(std::string error) {
    if (!saving()) {
        impl_->before_exit = false;
        impl_->open_load(std::move(error));
    }
}

void PauseMenu::close() {
    if (!saving()) {
        impl_->focus.clear();
        impl_->present({});
    }
}

void PauseMenu::request_exit(bool quit) {
    impl_->ask_exit(quit);
}

void PauseMenu::finish_save(bool success, std::string message) {
    impl_->finish(success, std::move(message));
}

void PauseMenu::update() {
    auto& m = *impl_;
    if (!visible()) {
        return;
    }
    auto* doc = document();
    if (!doc) {
        return;
    }
    if (auto* input = doc->GetElementById("save-name"); input && input->HasAttribute("disabled") != m.busy) {
        if (m.busy) {
            input->SetAttribute("disabled", true);
        } else {
            input->RemoveAttribute("disabled");
        }
    }
    if (!m.focus.empty()) {
        if (auto* target = doc->GetElementById(m.focus)) {
            m.focus.clear();
            target->Focus();
        }
    }
}

bool PauseMenu::visible() const {
    return !impl_->page.empty();
}
bool PauseMenu::saving() const {
    return impl_->busy;
}
bool PauseMenu::saved() const {
    return impl_->page == "save" && impl_->fields.at("status") == "done";
}

PauseScreen PauseMenu::screen() const {
    const auto& page = impl_->page;
    if (page == "pause") {
        return PauseScreen::Pause;
    }
    if (page == "save") {
        return PauseScreen::Save;
    }
    if (page == "load") {
        return PauseScreen::Load;
    }
    if (page == "overwrite") {
        return PauseScreen::Overwrite;
    }
    return page == "exit" ? PauseScreen::Exit : PauseScreen::Closed;
}

Rml::ElementDocument* PauseMenu::document() const {
    return impl_->document();
}

void PauseMenu::press(std::string_view action) {
    impl_->act(action);
}
void PauseMenu::pick(int index) {
    impl_->pick(index);
}
void PauseMenu::set_name(std::string name) {
    impl_->edit(std::move(name));
}

}  // namespace pat::ui
