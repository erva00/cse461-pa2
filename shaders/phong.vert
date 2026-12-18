#version 330 core
// Vertex shader: runs once for every vertex.
// It moves the vertex to the world and to the screen,
// and sends the normal and the texture coordinate to the fragment shader.
layout(location = 0) in vec3 aPos;     // position (from the VBO)
layout(location = 1) in vec3 aNormal;  // normal
layout(location = 2) in vec2 aUV;      // texture coordinate

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform mat3 normalMatrix;  // inverse transpose of the model matrix, for normals

out vec3 worldPos;  // these go to the fragment shader
out vec3 normal;
out vec2 uv;

void main() {
    vec4 wp = model * vec4(aPos, 1.0);    // position in the world
    worldPos = wp.xyz;
    normal = normalMatrix * aNormal;
    uv = aUV;
    gl_Position = projection * view * wp; // position on the screen
}
