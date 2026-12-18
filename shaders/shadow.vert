#version 330 core
// Shadow pass: move each vertex to where the light "sees" it. Only the depth matters here.
layout(location = 0) in vec3 vertexPosition;
uniform mat4 lightMatrix;   // the light's camera: projection * view
uniform mat4 modelMatrix;
void main() {
    gl_Position = lightMatrix * modelMatrix * vec4(vertexPosition, 1.0);
}
