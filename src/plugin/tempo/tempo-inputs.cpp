// Every tempo input the plugin offers. Each input lives in its own files
// under src/plugin/tempo/ and adds one line here.

#include "plugin/tempo/tempo-service.hpp"
#include "plugin/tempo/link-input.hpp"
#include "plugin/tempo/midi-clock-input.hpp"

namespace pm::tempo {

std::vector<std::unique_ptr<TempoInput>> createTempoInputs()
{
	std::vector<std::unique_ptr<TempoInput>> inputs;
	inputs.push_back(std::make_unique<LinkInput>());
	inputs.push_back(std::make_unique<MidiClockInput>());
	return inputs;
}

} // namespace pm::tempo
