//============================================================================
// Name        : TestSwitch.h
// Author      : Duarte Peixinho
// Description : A switch to compare one way of doing a thing with another: off
//               unless the environment variable of its name is set, or the
//               program (or a script: setTestSwitch) turns it on while it runs -
//               so one run of a game can measure itself both ways.
//                   static const TestSwitch whole("PYROS_WHOLE_MESHES");
//                   if (whole.On()) ...
//============================================================================

#ifndef TESTSWITCH_H
#define TESTSWITCH_H

#include <Pyros3D/Other/Export.h>
#include <atomic>
#include <string>

namespace p3d {

	class PYROS3D_API TestSwitch
	{
	public:
		// onValue: only that value of the variable turns it on (a feature's "=0"); any value when null
		explicit TestSwitch(const char* name, const char* onValue = nullptr);

		bool On() const { return state->load(std::memory_order_relaxed); }

		// On or off from now; a name nothing has asked for yet is kept for when it is
		static void Set(const std::string &name, const bool on);

	private:
		std::atomic<bool>* state;     // (the table's, never freed: a switch is a static)
	};

}

#endif /* TESTSWITCH_H */
