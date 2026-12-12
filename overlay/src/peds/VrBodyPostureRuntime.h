#pragma once

// Shared tracked full-body posture adapter used by VrBodyIK.cpp and host unit
// tests (tools/tests/test-body-posture.cpp).

// Transform complete branches so shoulders, skin attachments and fingers keep
// their relationship to the torso before the existing controller arm solve.
static void MovePostureJoint(RpHAnimHierarchy *hier, RwMatrix *mats,
	const int *parents, int joint, const CVector &position,
	const CVector &from, const CVector &to)
{
	const CVector origin=mats[joint].pos;
	for(int i=0;i<hier->numNodes;++i){
		if(i!=joint && !IsDescendantOf(i,joint,parents)) continue;
		RwMatrix &bone=mats[i];
		bone.pos=position+QuestBodyPosture::Swing(CVector(bone.pos)-origin,from,to);
		bone.right=QuestBodyPosture::Swing(bone.right,from,to);
		bone.up=QuestBodyPosture::Swing(bone.up,from,to);
		bone.at=QuestBodyPosture::Swing(bone.at,from,to);
		bone.flags=0;
	}
}

static void ApplyTrackedPosture(CPed *ped, RpHAnimHierarchy *hier,
	RwMatrix *mats, const UpperBodyBones &body, const CMatrix &visualBody,
	float authoredDrop, bool stabilizeHead = false)
{
	// Vehicles (including standing train passengers), transitions, ragdoll
	// and scripted poses retain their existing owners. Classic never enters.
	if(!UsesNativeCameraHead(ped) || ped->InVehicle() ||
	   gVehicleTransitionActive || ped->m_nPedState==PED_JUMP ||
	   hier->numNodes<=0 || hier->numNodes>MAX_BODY_IK_NODES){gTrackedStance.Reset();return;}
	float eyeRaw[3],anchorRaw[3],headRightRaw[3],headForwardRaw[3];
	if(!androidgame::VrGetViewBasis(eyeRaw,headRightRaw,nil,headForwardRaw) ||
	   !androidgame::VrGetOnFootBodyAnchor(anchorRaw)){gTrackedStance.Reset();return;}
	const int joints[]={body.waist,body.mid,body.torso,body.head,
		RpHAnimIDGetIndex(hier,BONE_upperlegl),RpHAnimIDGetIndex(hier,BONE_lowerlegl),
		RpHAnimIDGetIndex(hier,BONE_footl),RpHAnimIDGetIndex(hier,BONE_upperlegr),
		RpHAnimIDGetIndex(hier,BONE_lowerlegr),RpHAnimIDGetIndex(hier,BONE_footr)};
	for(int i=0;i<10;++i){
		if(joints[i]<0 || joints[i]>=hier->numNodes) return;
		for(int j=0;j<i;++j) if(joints[i]==joints[j]) return;
	}
	int parents[MAX_BODY_IK_NODES]; BuildParentTable(hier,parents);
	for(int i=0;i<3;++i) if(!IsDescendantOf(joints[i+1],joints[i],parents)) return;
	for(int side=0;side<2;++side){
		const int base=4+side*3;
		if(!IsDescendantOf(joints[base],body.waist,parents) ||
		   !IsDescendantOf(joints[base+1],joints[base],parents) ||
		   !IsDescendantOf(joints[base+2],joints[base+1],parents)) return;
	}
	QuestBodyPosture::Input input;
	for(int i=0;i<4;++i) input.spine[i]=mats[joints[i]].pos;
	RwMatrix feet[2];
	for(int side=0;side<2;++side){
		const int base=4+side*3;
		input.hip[side]=mats[joints[base]].pos;
		input.knee[side]=mats[joints[base+1]].pos;
		input.foot[side]=mats[joints[base+2]].pos;
		feet[side]=mats[joints[base+2]];
	}
	input.delta=CVector(eyeRaw[0]-anchorRaw[0],eyeRaw[1]-anchorRaw[1],eyeRaw[2]-anchorRaw[2]);
	// Horizontal roomscale following was already applied to the skeleton.
	input.delta-=visualBody.GetPosition()-ped->GetPosition();
	input.up=visualBody.GetUp(); input.forward=visualBody.GetForward();
	// If IK first starts during a button crouch there is no standing sample
	// yet. Keep native crouch height until standing establishes that reference.
	input.authoredDrop=authoredDrop < 0.0f ?
		ClampF(-DotProduct(input.delta,input.up),0.0f,10.0f) : authoredDrop;
	float headRaw[3];
	if(androidgame::VrGetOnFootSkeletonHead(headRaw)){
		float eyeForward,eyeHeight,eyeSide;
		androidgame::VrGetXboxHeadOffset(&eyeForward,&eyeHeight,&eyeSide);
		const CVector facing=QuestBodyPosture::Heading(
			CVector(headForwardRaw[0],headForwardRaw[1],headForwardRaw[2]),
			CVector(headRightRaw[0],headRightRaw[1],headRightRaw[2]),input.up,visualBody.GetForward());
		const CVector right=CrossProduct(facing,input.up);
		// The calibrated eye socket turns with the HMD. Keep the actual eye
		// fixed and move the anatomical neck behind it, rather than rotating
		// the torso around the original, unturned eye offset.
		input.headTarget=CVector(eyeRaw[0],eyeRaw[1],eyeRaw[2])-
			(facing*eyeForward+input.up*eyeHeight+right*eyeSide);
		input.hasHeadTarget=true;
	}
	if(gUpperBody.balance.valid){
		input.balance=gUpperBody.balance;
		input.balance.headFromWaist=FromBasisLocal(input.balance.headFromWaist,visualBody);
		input.balance.feetFromWaist=FromBasisLocal(input.balance.feetFromWaist,visualBody);
		for(int i=0;i<4;++i) input.balance.spineFromWaist[i]=FromBasisLocal(input.balance.spineFromWaist[i],visualBody);
	}
	CVector contactFeet[2]={input.foot[0],input.foot[1]};
	const bool planting=ped->bIsStanding && !ped->bIsInTheAir && ped->m_nMoveState<=PEDMOVE_STILL;
	const bool authoredButtonCrouch = ped->bIsDucking && !androidgame::VrPhysicalCrouchActive();
	// Standing contacts need the same anatomical origin as the corrected
	// pelvis. Otherwise a half-turn leaves feet at the old entity-frame
	// offset. Native locomotion keeps its animated contact candidates.
	if((authoredButtonCrouch || planting) && input.hasHeadTarget && input.balance.valid){
		const CVector waist=input.headTarget-input.balance.headFromWaist-
			QuestBodyPosture::Lean(input.delta,input.up)*.82f;
		CVector shift=waist+input.balance.feetFromWaist-(contactFeet[0]+contactFeet[1])*.5f;
		shift-=input.up*DotProduct(shift,input.up);
		contactFeet[0]+=shift;contactFeet[1]+=shift;
	}
	gTrackedStance.Begin(ped,ped->GetClump(),CTimer::GetFrameCounter(),
		ped->GetPosition(),visualBody.GetForward(),planting,true);
	gTrackedStance.Advance(contactFeet,CTimer::GetTimeStep()/50.0f);
	if(planting){
		for(int side=0;side<2;++side){
			const CVector candidate=gTrackedStance.Candidate(side,contactFeet[side]);
			CColPoint hit; CEntity *ground=nil;
			// Static terrain only: never retain a dangling platform reference
			// or attach a foot to a passing vehicle/pedestrian.
			const bool found=CWorld::ProcessVerticalLine(candidate+CVector(0,0,0.4f),
				candidate.z-0.5f,hit,ground,true,false,false,false,false,false,nil);
			input.footTarget[side]=gTrackedStance.Contact(side,contactFeet[side],
				found ? hit.point : candidate,found ? hit.normal : CVector(0,0,1),found);
			const CVector normal=gTrackedStance.Normal(side);
			feet[side].right=QuestBodyPosture::Swing(feet[side].right,CVector(0,0,1),normal);
			feet[side].up=QuestBodyPosture::Swing(feet[side].up,CVector(0,0,1),normal);
			feet[side].at=QuestBodyPosture::Swing(feet[side].at,CVector(0,0,1),normal);
			CVector footRight=feet[side].right,footUp=feet[side].up,footAt=feet[side].at;
			gTrackedStance.Orient(side,footRight,footUp,footAt);
			feet[side].right=footRight;feet[side].up=footUp;feet[side].at=footAt;
		}
		input.hasFootTargets=true;
	}
	else if(authoredButtonCrouch && input.balance.valid){
		input.footTarget[0]=contactFeet[0];input.footTarget[1]=contactFeet[1];input.hasFootTargets=true;
	}
	QuestBodyPosture::Output solved;
	if(!QuestBodyPosture::Solve(input,solved)) return;
	for(int side=0;side<2;++side)
		if(planting && !gTrackedStance.IsSwinging(side) &&
		   (solved.foot[side]-input.footTarget[side]).MagnitudeSqr()>0.0025f)
			gTrackedStance.Release(side); // Reach limit requires a new contact, not a stretched leg.
	// When walking head bob is disabled, remove stride-induced pelvis sway
	// from the initial waist->mid reference vector so MovePostureJoint only
	// bends the spine for physical lean/crouch rather than swinging torso/head
	// opposite to the animated walking pelvis. Animated leg positions were
	// already captured above in input.hip/knee/foot and feet[].
	if(stabilizeHead && !authoredButtonCrouch && input.balance.valid){
		mats[body.waist].pos = CVector(mats[body.mid].pos) - input.balance.spineFromWaist[1];
	}
	for(int i=0;i<3;++i){
		const CVector from=CVector(mats[joints[i+1]].pos)-CVector(mats[joints[i]].pos);
		MovePostureJoint(hier,mats,parents,joints[i],solved.spine[i],from,
			solved.spine[i+1]-solved.spine[i]);
	}
	for(int side=0;side<2;++side){
		const int hip=joints[4+side*3], knee=joints[5+side*3], foot=joints[6+side*3];
		MovePostureJoint(hier,mats,parents,hip,solved.hip[side],
			CVector(mats[knee].pos)-CVector(mats[hip].pos),solved.knee[side]-solved.hip[side]);
		MovePostureJoint(hier,mats,parents,knee,solved.knee[side],
			CVector(mats[foot].pos)-CVector(mats[knee].pos),solved.foot[side]-solved.knee[side]);
		// Preserve the animation's foot orientation, including gait. This is
		// per-frame contact preservation, not persistent terrain foot planting.
		const CMatrix current=MatrixFromRw(mats[foot]);
		const CMatrix original=MatrixFromRw(feet[side]);
		for(int i=0;i<hier->numNodes;++i){
			if(i!=foot && !IsDescendantOf(i,foot,parents)) continue;
			RwMatrix &bone=mats[i];
			bone.pos=solved.foot[side]+FromBasisLocal(ToBasisLocal(CVector(bone.pos)-current.GetPosition(),current),original);
			bone.right=FromBasisLocal(ToBasisLocal(bone.right,current),original);
			bone.up=FromBasisLocal(ToBasisLocal(bone.up,current),original);
			bone.at=FromBasisLocal(ToBasisLocal(bone.at,current),original);
			bone.flags=0;
		}
	}
}
