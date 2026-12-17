#pragma once

namespace Rml {
class Context;
}

namespace pat::engine {

/// Optional internal hook for a backend that can reuse bindings during a single RmlUi render.
class UiRenderPass {
public:
    virtual void render_context(Rml::Context& context) = 0;

protected:
    ~UiRenderPass() = default;
};

}  // namespace pat::engine
