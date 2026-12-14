#pragma once
#ifndef LIBERTYVR_VR_ONBOARDING_H
#define LIBERTYVR_VR_ONBOARDING_H

namespace VrOnboarding {

enum Step {
	STEP_DRAW_WEAPON = 0,
	STEP_AIM_OR_FIRE = 1,
	STEP_OPEN_PDA = 2,
	STEP_GRAB_WHEEL = 3,
	STEP_COUNT = 4
};

struct Progress {
	bool active = false;
	bool completed = false;
	int currentStep = STEP_DRAW_WEAPON;
	bool stepDone[STEP_COUNT] = {};

	void Start()
	{
		active = true;
		completed = false;
		currentStep = STEP_DRAW_WEAPON;
		for(int i = 0; i < STEP_COUNT; ++i)
			stepDone[i] = false;
	}

	void Skip()
	{
		active = false;
		completed = true;
	}

	int CompletedCount() const
	{
		int n = 0;
		for(int i = 0; i < STEP_COUNT; ++i)
			if(stepDone[i]) ++n;
		return n;
	}

	const char *CurrentPrompt() const
	{
		if(!active || completed)
			return "";
		switch(currentStep){
		case STEP_DRAW_WEAPON:
			return "VR TUTORIAL (1/4): REACH TO WAIST/CHEST & GRIP TO DRAW A WEAPON";
		case STEP_AIM_OR_FIRE:
			return "VR TUTORIAL (2/4): GRIP FOREGRIP FOR TWO-HAND AIM OR PULL TRIGGER";
		case STEP_OPEN_PDA:
			return "VR TUTORIAL (3/4): REACH TO CHEST & GRIP TO OPEN LOVEPAD PDA";
		case STEP_GRAB_WHEEL:
			return "VR TUTORIAL (4/4): ENTER A CAR & GRIP THE STEERING WHEEL";
		default:
			return "";
		}
	}

	// Evaluates live gameplay actions. Returns true on the exact frame a step
	// completes so the caller can play haptic feedback and refresh HUD hints.
	bool Update(bool weaponHeld, bool twoHandOrFired, bool pdaOpen, bool wheelGrabbed)
	{
		if(!active || completed)
			return false;
		bool satisfied = false;
		switch(currentStep){
		case STEP_DRAW_WEAPON: satisfied = weaponHeld; break;
		case STEP_AIM_OR_FIRE: satisfied = twoHandOrFired; break;
		case STEP_OPEN_PDA:    satisfied = pdaOpen; break;
		case STEP_GRAB_WHEEL:  satisfied = wheelGrabbed; break;
		default: break;
		}
		if(!satisfied)
			return false;
		stepDone[currentStep] = true;
		++currentStep;
		if(currentStep >= STEP_COUNT){
			active = false;
			completed = true;
		}
		return true;
	}
};

} // namespace VrOnboarding

#endif
