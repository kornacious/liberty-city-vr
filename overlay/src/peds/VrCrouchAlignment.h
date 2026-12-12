#pragma once

// Shared crouch-pose basis and grounded skeleton alignment helpers used by
// VrBodyIK.cpp and host unit tests (tools/tests/test-quest-crouch.cpp).

// The authored pose can turn the pelvis relative to the entity matrix.
// Measure anatomical right from the hips instead of assuming entity right
// is also the skeleton's right (that assumption preserves a 90-degree twist).
static bool BuildCrouchPoseBasis(const CVector &leftHip,
	const CVector &rightHip, const CMatrix &visualBody, CMatrix &poseBody)
{
	CVector up = visualBody.GetUp();
	if(up.MagnitudeSqr() <= 1.0e-8f)
		return false;
	up.Normalise();
	CVector right = rightHip-leftHip;
	right -= up*DotProduct(right, up);
	if(right.MagnitudeSqr() <= 1.0e-8f)
		return false;
	right.Normalise();
	poseBody = visualBody;
	poseBody.GetRight() = right;
	poseBody.GetUp() = up;
	poseBody.GetForward() = CrossProduct(up, right);
	return true;
}

static void AlignCrouchAxes(RwMatrix &frame,
	const CMatrix &poseBody, const CMatrix &visualBody)
{
	frame.right = FromBasisLocal(ToBasisLocal(frame.right, poseBody), visualBody);
	frame.up = FromBasisLocal(ToBasisLocal(frame.up, poseBody), visualBody);
	frame.at = FromBasisLocal(ToBasisLocal(frame.at, poseBody), visualBody);
}

static void AlignGroundedSkeleton(CPed *ped, RpHAnimHierarchy *hier,
	RwMatrix *mats, const CMatrix &visualBody)
{
	const bool authoredButtonCrouch = ped->bIsDucking && !androidgame::VrPhysicalCrouchActive();
	if(!authoredButtonCrouch){
		// Upper-body stabilization already follows visualBody. Carry the
		// animated pelvis and legs from the native heading into that same
		// frame, retaining gait, foot pitch and pelvis sway.
		const CMatrix &nativeBody = ped->GetMatrix();
		const int lowerBody[] = { BONE_waist,
			BONE_upperlegl, BONE_lowerlegl, BONE_footl,
			BONE_upperlegr, BONE_lowerlegr, BONE_footr };
		const CVector root = visualBody.GetPosition();
		for(unsigned int i = 0; i < sizeof(lowerBody)/sizeof(lowerBody[0]); i++){
			const int index = RpHAnimIDGetIndex(hier, lowerBody[i]);
			if(index < 0 || index >= hier->numNodes)
				continue;
			RwMatrix &bone = mats[index];
			bone.pos = root + FromBasisLocal(
				ToBasisLocal(CVector(bone.pos)-root, nativeBody), visualBody);
			AlignCrouchAxes(bone, nativeBody, visualBody);
		}
		return;
	}
	const int leftHip = RpHAnimIDGetIndex(hier, BONE_upperlegl);
	const int rightHip = RpHAnimIDGetIndex(hier, BONE_upperlegr);
	if(leftHip < 0 || rightHip < 0 ||
	   leftHip >= hier->numNodes || rightHip >= hier->numNodes)
		return;
	CMatrix poseBody;
	if(!BuildCrouchPoseBasis(mats[leftHip].pos, mats[rightHip].pos,
	   visualBody, poseBody))
		return;
	const CVector root = visualBody.GetPosition();
	for(int i = 0; i < hier->numNodes; i++){
		RwMatrix &bone = mats[i];
		bone.pos = root + FromBasisLocal(
			ToBasisLocal(CVector(bone.pos)-root, poseBody), visualBody);
		AlignCrouchAxes(bone, poseBody, visualBody);
	}
}
