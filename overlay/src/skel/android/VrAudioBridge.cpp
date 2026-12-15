#include "common.h"
#include "QuestAudio.h"
#include "QuestAudioListener.h"
#include "Camera.h"
#include "vulkan/rwvk.h"
#include <cstring>

extern void VrUpdateFirstPersonAnchor(bool postPhysics);

namespace {
QuestAudio::Listener gAudioListener;
CVector gAudioListenerPosition;
}

void
QuestAudio::UpdateListener()
{
	// Audio is serviced after simulation but before render camera setup.
	// Refresh the anchor only: do not replace TheCamera's simulation matrix,
	// rebase render hands, or run the post-physics rendering side effects here.
	VrUpdateFirstPersonAnchor(false);
	float left[3], up[3], forward[3], position[3];
	const bool firstPerson = rw::vulkan::getFirstPersonViewFrame(left, up, forward, position) != 0;
	if(!firstPerson){
		// Theater/third-person fallback follows the game view. Derive LEFT
		// from the view axes rather than relying on the historical GetRight
		// naming or on a matrix previously overwritten by render setup.
		const CVector &f = TheCamera.GetForward();
		const CVector &u = TheCamera.GetUp();
		CVector l = CrossProduct(u, f);
		l.Normalise();
		const CVector &p = TheCamera.GetPosition();
		left[0] = l.x; left[1] = l.y; left[2] = l.z;
		forward[0] = f.x; forward[1] = f.y; forward[2] = f.z;
		up[0] = u.x; up[1] = u.y; up[2] = u.z;
		position[0] = p.x; position[1] = p.y; position[2] = p.z;
	}
	memcpy(gAudioListener.left, left, sizeof(left));
	memcpy(gAudioListener.forward, forward, sizeof(forward));
	memcpy(gAudioListener.up, up, sizeof(up));
	memcpy(gAudioListener.position, position, sizeof(position));
	gAudioListenerPosition = CVector(position[0], position[1], position[2]);
	// Latch base orientation now; CommitListenerBaseOrientation() publishes it
	// to the RT thread after ProcessActiveQueues() updates all 3D voices.
	QuestAudio::LatchListenerBaseOrientation(firstPerson);
}

const CVector &
QuestAudio::ListenerPosition()
{
	return gAudioListenerPosition;
}

void
QuestAudio::TranslateEntity(const CVector &world, CVector &local)
{
	const float position[3] = {world.x, world.y, world.z};
	float translated[3];
	gAudioListener.Translate(position, translated);
	local = CVector(translated[0], translated[1], translated[2]);
}
