# VR ragdolls

Open TRAFFIC > RAGDOLL to enable ragdolls and tune body weight, vehicle braking,
car grip and bullet reaction. Changes apply immediately and retain their saved
preferences. Braking supports 0–2000%; zero disables the added braking response.
Grip acts through contact friction and does not attach a body to the vehicle.

GTA III's original rigid NPC frame trees and compatible skinned replacements
are both supported. The adapter captures world poses and writes rigid frames
back relative to their solved parents, without moving the native entity root.
Neck and clavicle particles are virtual joints with separate positions; they
never compete with the torso or upper arms for a model matrix. Skins without
the optional middle-spine bone receive a virtual spine particle as well.
Player, mission, vehicle-occupant and underwater actors retain native handling.
Deliberate NPC dives, evasive steps, cover and ongoing getups also retain their
native animations and callbacks. A live ragdoll is admitted only for a finite
native knockdown after its recovery timer is initialized. Its pose override stops as soon as the native state leaves the fall, including
the first getup frame; deaths still convert an existing live ragdoll in place,
and dead ragdolls release immediately if a paramedic resuscitates the ped.
Ambient NPC getup checks use a bounded upright body volume against current
nearby vehicle collision geometry. An old contact pointer or a fallen limb
touching the car does not by itself prevent recovery. A vehicle actually
obstructing the legs, torso or head still blocks getup. Player, mission,
vehicle-occupant and ragdoll-disabled recovery paths retain their native gate.

New settings start with ragdolls OFF, vehicle braking 200%, grip 150%, bullet
reaction 100% and body weight 200%. Existing saved preferences take precedence.

The solver uses 19 points, natural human gravity, decaying initial collapse
muscle tone, momentum-conserving joint angular damping, rigid pelvis/ribcage
cluster preservation, symmetric multi-pass bone lengths, anatomical
knee/elbow/hip/shoulder/spine limits, and limb/trunk self-contact pairs. Shared
knee and elbow hinge planes keep thighs, calves, feet, upper arms, forearms and
hands oriented consistently without rubber-hose twist, including near straight
limbs. Captured model axes and unsimulated child bones remain compatible with
the skin.

Explosions reactivate nearby eligible corpses within a bounded activation
budget and apply impulses to existing ragdolls.

Car contacts use bounded collision shapes and triangles, swept movement and
surface velocity. Nearby static triangles, boxes and spheres are gathered from
world sectors into bounded caches. Joint and interior limb probes prevent fast
motion from crossing thin walls. Contact position correction and velocity
response are separate to avoid converting overlap repair into an extra launch.

Pose storage covers the 220-ped pool. Expensive simulation is scheduled separately:
at most 12 bodies, 18 steps and 72 anatomy passes per update. Priority contacts
retain fine steps; background bodies may combine intervals up to 50 ms. Waiting
and sleeping bodies retain their poses. This bounds work under crowd load; it
does not guarantee identical update frequency for an arbitrarily large crowd.

Carried bodies use a short presentation transform between their solved support
pose and the current car pose. The same coordinates are used for skin matrices,
bounds, sectors and bullet queries. Invalid, expired, recycled or abruptly moved
support rejects transport. The simulation remains free to slide or lose contact.
Current-step gravity is not counted again as a new impact against the car.

The entity root tracks the ragdoll pelvis when clear of dynamic vehicles and
solid walls so shadows, collision capsules, and getup or medic-resuscitation
positions stay with the body instead of snapping back to the pre-ragdoll spot.
Body bounds follow the actual joints; ordinary population and corpse-age
cleanup remain in force. Passive static/ground steps enforce kinetic energy
conservation so pinned limbs or curb steps cannot self-launch. This is an
approximate particle solver, not a full rigid-body engine or inter-corpse
contact simulation.

Host tests cover illegal takeover poses, falls, settling, high-speed car/wall
contacts, moving support, reaction impulses, scheduling, leg orientation and
visibility helpers. GTA III integration checks exercise both vehicle processing
orders, native bullet-proxy exclusion, rigid/skinned pose capture and rendering.
Optional local-model checks read original NPC hierarchies without exporting
their data. See [the test guide](../../tools/tests/README.md). Desktop timings
and compiled assertions do not establish Quest frame times or visual feel.
