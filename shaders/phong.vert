#version 330 core
// Vertex shader: runs once for every vertex.
// It moves the vertex to the world and to the screen,
// and sends the normal and the texture coordinate to the fragment shader.
layout(location = 0) in vec3 vertexPosition;  // position (from the VBO)
layout(location = 1) in vec3 vertexNormal;    // normal
layout(location = 2) in vec2 vertexUV;        // texture coordinate

uniform mat4 modelMatrix;
uniform mat4 viewMatrix;
uniform mat4 projectionMatrix;
uniform mat3 normalMatrix;  // inverse transpose of the model matrix, for normals

out vec3 worldPosition;     // these go to the fragment shader
out vec3 worldNormal;
out vec2 uv;

void main() {
    vec4 position = modelMatrix * vec4(vertexPosition, 1.0); // position in the world
    worldPosition = position.xyz;
    worldNormal = normalMatrix * vertexNormal;
    uv = vertexUV;
    gl_Position = projectionMatrix * viewMatrix * position;  // position on the screen
}
