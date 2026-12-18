#version 330 core
// Shadow pass: move each vertex to where the light "sees" it. Only the depth matters here.
layout(location = 0) in vec3 aPos;
uniform mat4 lightSpace; // the light's camera: projection * view
uniform mat4 model;
void main() {
    gl_Position = lightSpace * model * vec4(aPos, 1.0);
}
