// Every tempo input the plugin offers. Each input lives in its own files
// under src/plugin/tempo/ and adds one line here.

#include "plugin/tempo/tempo-service.hpp"
#include "plugin/tempo/audio-input.hpp"

namespace pm::tempo {

std::vector<std::unique_ptr<TempoInput>> createTempoInputs()
{
	std::vector<std::unique_ptr<TempoInput>> inputs;
	inputs.push_back(std::make_unique<AudioInput>());
	return inputs;
}

} // namespace pm::tempo
