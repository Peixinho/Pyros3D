//============================================================================
// Name        : TestSwitch.cpp
// Author      : Duarte Peixinho
// Description : Switches to compare one way of doing a thing with another
//============================================================================

#include <Pyros3D/Utils/TestSwitch/TestSwitch.h>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

namespace p3d {

	namespace {
		struct Table { std::mutex lock; std::map<std::string, std::atomic<bool>*> states; };
		Table &Switches() { static Table* t = new Table(); return *t; }
	}

	TestSwitch::TestSwitch(const char* name, const char* onValue)
	{
		Table &t = Switches();
		std::lock_guard<std::mutex> l(t.lock);
		std::atomic<bool>* &s = t.states[name];
		if (!s)
		{
			const char* e = std::getenv(name);
			s = new std::atomic<bool>(e != nullptr && (onValue == nullptr || std::strcmp(e, onValue) == 0));
		}
		state = s;
	}

	void TestSwitch::Set(const std::string &name, const bool on)
	{
		Table &t = Switches();
		std::lock_guard<std::mutex> l(t.lock);
		std::atomic<bool>* &s = t.states[name];
		if (!s) s = new std::atomic<bool>(on);
		else s->store(on, std::memory_order_relaxed);
	}

}
