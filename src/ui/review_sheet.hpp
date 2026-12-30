#pragma once

#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/explanation.hpp"

#include <RmlUi/Core.h>

#include <filesystem>
#include <initializer_list>
#include <map>
#include <string>

namespace pat::ui::detail {

/// Visit child terms in display order, with the top-level terms at depth zero.
template <class Add>
void visit_explanation_terms(const Explanation& node, const Add& add, int depth = 0) {
    for (const auto& term : node.terms) {
        add(term, depth);
        visit_explanation_terms(term, add, depth + 1);
    }
}

/// Common modal shell for the 1920 x 1080 review boards. Bound nodes in the map
/// keep stable addresses for the entire life of the model, including hot reloads.
struct ReviewSheet {
    Rml::Context* context = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle model;
    std::string name;
    std::map<std::string, std::string> fields;
    std::string page;
    bool busy = false;

    Rml::ElementDocument* document() const { return context->GetDocument(name); }

    template <class Controller>
    bool load(engine::UiContext& ui,
              const std::filesystem::path& path,
              const loc::Localizer& strings,
              const char* id,
              std::initializer_list<const char*> names,
              Controller& owner,
              Rml::DataTypeRegister* types = nullptr) {
        context = ui.context();
        loc = &strings;
        auto ctor = context->CreateDataModel(id, types);
        if (!ctor)
            return false;
        name = id;
        for (const char* field : names) {
            ctor.Bind(field, &fields[field]);
        }
        ctor.Bind("page", &page);
        ctor.Bind("busy", &busy);
        owner.bind(ctor);
        model = ctor.GetModelHandle();
        ctor.BindEventCallback("act",
                               [&owner](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty())
                                       owner.act(args.front().Get<Rml::String>());
                               });
        ctor.BindEventCallback(
            "key", [&owner](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                if (event.GetParameter<int>("key_identifier", 0) == Rml::Input::KI_ESCAPE) {
                    event.StopPropagation();
                    owner.act("escape");
                }
            });
        auto* doc = ui.load_document(path);
        if (!doc || doc->GetId() != name) {
            if (doc) {
                doc->Close();
                context->Update();
            }
            return false;
        }
        doc->Hide();
        return true;
    }

    void present(const std::string& next) {
        page = next;
        model.DirtyAllVariables();
        if (auto* doc = document()) {
            if (page.empty())
                doc->Hide();
            else if (!doc->IsVisible() || !doc->IsModal())
                doc->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Document);
        }
    }

    // Tear down callbacks before the controller's bound members are destroyed.
    void unload() {
        if (name.empty())
            return;
        if (auto* doc = document()) {
            doc->Close();
            context->Update();
        }
        context->RemoveDataModel(name);
        name.clear();
    }
};
}  // namespace pat::ui::detail
