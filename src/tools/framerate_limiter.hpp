
#ifndef FRAMERATE_LIMITER_HPP
#define FRAMERATE_LIMITER_HPP

#include <ui/Graphics.hpp>

class cFramerateLimiter {
public:
	static const int DEFAULT_FPS = 60;
	cFramerateLimiter(int desired_fps = DEFAULT_FPS);
	cFramerateLimiter(double desired_fps);
	
	void frame_finished();
	
private:
	
	ui::Clock clock;
	const ui::Int64 desired_microseconds_per_frame; 
};

#endif
