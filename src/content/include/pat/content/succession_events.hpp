#pragma once

namespace pat::sim {
class Simulation;
}

namespace pat::content {

struct SessionContent;

/// Installs the events of succession.v3 before the starting or saved world is restored.
void install_succession_events(sim::Simulation& simulation, const SessionContent& content);

}  // namespace pat::content
