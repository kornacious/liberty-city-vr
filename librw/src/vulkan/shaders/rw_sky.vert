#version 450

// Fullscreen triangle at far depth (z = 1.0) for the 360-degree VR horizon sky
// dome gradient. Rendered at the start of the first-person scene pass so all
// opaque geometry overwrites it and transparent clouds/particles blend over it.

layout(location = 0) out vec2 fragNdc;

void main()
{
	vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
	fragNdc = uv * 2.0 - 1.0;
	gl_Position = vec4(fragNdc, 1.0, 1.0);
}
