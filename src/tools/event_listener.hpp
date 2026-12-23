#ifndef EVENT_LISTENER_HPP
#define EVENT_LISTENER_HPP

#include <ui/Graphics.hpp>

class iEventListener {
	
public:
	
	virtual bool handle_event(const ui::Event&) = 0;
	
	virtual ~iEventListener() {}
	
};

#endif
