// main.cpp
// This file opens the window, moves the camera, checks collisions, makes shadows and draws the scene.

#include <glad/gl.h>                     // OpenGL functions
#include <GLFW/glfw3.h>                  // window, keyboard, mouse
#include <glm/glm.hpp>                   // vectors and matrices
#include <glm/gtc/matrix_transform.hpp>  // translate, rotate, lookAt, perspective...
#include <glm/gtc/type_ptr.hpp>          // send a glm matrix to OpenGL

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

#include "scene.h"

// ==================== SETTINGS ====================
const float MOVE_SPEED = 3.0f;            // camera speed, meters per second
const float MOUSE_SENSITIVITY = 0.1f;     // how many degrees we turn for 1 pixel of mouse move
const float ZOOM_STEP = 2.0f;             // how many degrees the fov changes for 1 step of the scroll wheel
const float CAMERA_MARGIN = 0.25f;        // the camera can not come closer than this to a box
const int SHADOW_MAP_SIZE = 2048;         // shadow map size in pixels; bigger = sharper but slower
const int MAX_POINT_LIGHTS = 16;          // must be the same as MAX_POINT_LIGHTS in phong.frag
const int MAX_DIRECTIONAL_LIGHTS = 8;     // must be the same as MAX_DIRECTIONAL_LIGHTS in phong.frag
const int MAX_SHADOW_LIGHTS = 4;          // only the first 4 directional lights get shadows

// ==================== GLOBAL VARIABLES ====================
Scene scene;                       // everything we read from the XML

// Camera
glm::vec3 cameraPosition;          // where the camera is now
glm::vec3 cameraUp;                // the "up" direction from the XML
glm::vec3 startForward;            // start "forward" direction, flat (90 degrees to up)
glm::vec3 startRight;              // start "right" direction, flat
float yaw = 0.0f;                  // turn left/right, in degrees (0 = startForward)
float pitch = 0.0f;                // look up/down, in degrees
float fov = 60.0f;                 // field of view in degrees; the scroll wheel changes it
double lastMouseX = 0, lastMouseY = 0; // mouse position at the last mouse move
bool ignoreNextMouseMove = true;   // true = do not turn the camera at the next mouse move

// Lights and shadows
int pointLightCount = 0;           // how many lights we really use (not more than the MAX values)
int directionalLightCount = 0;
int shadowLightCount = 0;
unsigned int shadowFramebuffer = 0; // a place to draw into that is not the screen
unsigned int shadowMapTexture = 0;  // depth pictures, one layer for each shadow light
std::vector<glm::mat4> lightMatrices; // the "camera" of each shadow light: projection * view
std::vector<bool> castsShadow;     // castsShadow[i] = false for the room shell

// ==================== SHADER HELPERS ====================

// Read a whole text file into a string.
static std::string readTextFile(const std::string& path) {
    std::ifstream file(path);
    if (!file) { std::cerr << "Dosya acilamadi: " << path << "\n"; return ""; }
    std::stringstream stream; stream << file.rdbuf();
    return stream.str();
}

// Find a shader file: first in the folder CMake gave us, if not there, in "shaders/" here.
static std::string findShaderFile(const std::string& fileName) {
    std::string path = std::string(SHADER_DIR) + fileName;
    if (std::ifstream(path).good()) return path;
    return "shaders/" + fileName;
}

// Compile one shader file (vertex or fragment). If there is an error, print it.
static unsigned int compileShader(GLenum shaderType, const std::string& path) {
    std::string code = readTextFile(path);
    const char* codeText = code.c_str();
    unsigned int shader = glCreateShader(shaderType);
    glShaderSource(shader, 1, &codeText, nullptr); // give the code to OpenGL
    glCompileShader(shader);                       // compile it on the GPU driver
    int success; glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[2048]; glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::cerr << "Shader derleme hatasi (" << path << "):\n" << log << "\n";
    }
    return shader;
}

// Make a shader program = vertex shader + fragment shader linked together.
static unsigned int createShaderProgram(const std::string& vertexFile, const std::string& fragmentFile) {
    unsigned int vertexShader = compileShader(GL_VERTEX_SHADER, findShaderFile(vertexFile));
    unsigned int fragmentShader = compileShader(GL_FRAGMENT_SHADER, findShaderFile(fragmentFile));
    unsigned int program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);                        // connect the two shaders
    int success; glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[2048]; glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        std::cerr << "Shader baglama hatasi:\n" << log << "\n";
    }
    glDeleteShader(vertexShader);                  // the program keeps a copy, we can delete these
    glDeleteShader(fragmentShader);
    return program;
}

// A "uniform" is a value we send from C++ to the shader (like light position or color).
// getUniformLocation finds where a uniform is. We remember the answer, so we do not ask again every frame.
static GLint getUniformLocation(unsigned int program, const std::string& name) {
    static std::map<std::pair<unsigned int, std::string>, GLint> savedLocations;
    auto key = std::make_pair(program, name);
    auto found = savedLocations.find(key);
    if (found != savedLocations.end()) return found->second;
    return savedLocations[key] = glGetUniformLocation(program, name.c_str());
}
// Short helper functions to send different types to the shader.
static void setMat4(unsigned int program, const std::string& name, const glm::mat4& value) { glUniformMatrix4fv(getUniformLocation(program, name), 1, GL_FALSE, glm::value_ptr(value)); }
static void setMat3(unsigned int program, const std::string& name, const glm::mat3& value) { glUniformMatrix3fv(getUniformLocation(program, name), 1, GL_FALSE, glm::value_ptr(value)); }
static void setVec3(unsigned int program, const std::string& name, const glm::vec3& value) { glUniform3fv(getUniformLocation(program, name), 1, glm::value_ptr(value)); }
static void setFloat(unsigned int program, const std::string& name, float value) { glUniform1f(getUniformLocation(program, name), value); }
static void setInt(unsigned int program, const std::string& name, int value) { glUniform1i(getUniformLocation(program, name), value); }

// ==================== CAMERA ====================

// Read the start camera from the XML: position, up, fov, and the yaw/pitch angles from the gaze.
static void setupCamera() {
    const Camera& camera = scene.camera;
    cameraPosition = camera.position;
    cameraUp = camera.up;
    fov = camera.fov;
    // Split the gaze into a flat part (90 degrees to up) and an up part.
    glm::vec3 flatGaze = camera.gaze - glm::dot(camera.gaze, cameraUp) * cameraUp;
    if (glm::length(flatGaze) < 1e-4f) // looking straight up or down: pick any flat direction
        flatGaze = glm::cross(cameraUp, fabs(cameraUp.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0));
    startForward = glm::normalize(flatGaze);
    startRight = glm::normalize(glm::cross(startForward, cameraUp));
    yaw = 0.0f;                                                                            // we start looking at startForward
    pitch = glm::degrees(asin(std::clamp(glm::dot(camera.gaze, cameraUp), -1.0f, 1.0f))); // start up/down angle
    pitch = std::clamp(pitch, -89.0f, 89.0f);
}

// The direction the camera looks at, made from yaw and pitch.
// yaw turns us on the flat ground (around "up"). pitch tilts us up or down.
// This works even if "up" is not Y (for example a Z-up scene).
static glm::vec3 getCameraFront() {
    float yawRadians = glm::radians(yaw), pitchRadians = glm::radians(pitch);
    glm::vec3 flatDirection = cosf(yawRadians) * startForward + sinf(yawRadians) * startRight;
    return glm::normalize(cosf(pitchRadians) * flatDirection + sinf(pitchRadians) * cameraUp);
}

// ==================== HIT TEST ====================

// Is point p inside the box [boxMin, boxMax]?
static bool isInsideBox(const glm::vec3& p, const glm::vec3& boxMin, const glm::vec3& boxMax) {
    return p.x > boxMin.x && p.x < boxMax.x && p.y > boxMin.y && p.y < boxMax.y && p.z > boxMin.z && p.z < boxMax.z;
}

// Is the camera outside the world bounds (with the margin)?
static bool isOutsideWorld(const glm::vec3& p) {
    glm::vec3 margin(CAMERA_MARGIN);
    return glm::any(glm::lessThan(p, scene.worldBoundsMin + margin)) ||
           glm::any(glm::greaterThan(p, scene.worldBoundsMax - margin));
}

// Is this camera position allowed?
// No if it is outside the world bounds. No if it is inside any collidable box. Otherwise yes.
static bool isCameraPositionAllowed(const glm::vec3& p) {
    if (isOutsideWorld(p)) return false;
    glm::vec3 margin(CAMERA_MARGIN);
    for (const Instance& instance : scene.instances) {
        if (!instance.collidable) continue;        // skip things like the room shell
        if (isInsideBox(p, instance.hitBoxMin - margin, instance.hitBoxMax + margin)) // the box is made a little bigger
            return false;
    }
    return true;
}

// We are already in a bad place: the XML put the camera inside a box or outside the world.
// Then a move is OK only if it goes OUT: away from the middle of every box we are in,
// and toward the middle of the world if we are outside it.
// Without this rule the camera could walk straight through that object.
static bool isMovingOut(const glm::vec3& from, const glm::vec3& to) {
    glm::vec3 margin(CAMERA_MARGIN);
    glm::vec3 worldCenter = (scene.worldBoundsMin + scene.worldBoundsMax) * 0.5f;
    if (isOutsideWorld(from) && glm::distance(to, worldCenter) > glm::distance(from, worldCenter))
        return false;                              // going even further out of the world
    for (const Instance& instance : scene.instances) {
        if (!instance.collidable) continue;
        bool isInside = isInsideBox(from, instance.hitBoxMin - margin, instance.hitBoxMax + margin);
        glm::vec3 boxCenter = (instance.hitBoxMin + instance.hitBoxMax) * 0.5f;
        if (isInside && glm::distance(to, boxCenter) <= glm::distance(from, boxCenter))
            return false;                          // going deeper into this box
    }
    return true;
}

// ==================== MOUSE AND KEYBOARD ====================
// GLFW calls the "on..." functions by itself when the mouse moves, the wheel turns, etc.

// Mouse moved -> turn the camera (FPS look-around).
static void onMouseMove(GLFWwindow*, double mouseX, double mouseY) {
    if (ignoreNextMouseMove) { lastMouseX = mouseX; lastMouseY = mouseY; ignoreNextMouseMove = false; } // no jump
    float moveX = float(mouseX - lastMouseX);
    float moveY = float(lastMouseY - mouseY);  // screen y grows downwards, so we turn it around
    lastMouseX = mouseX; lastMouseY = mouseY;
    yaw += moveX * MOUSE_SENSITIVITY;          // left/right
    pitch += moveY * MOUSE_SENSITIVITY;        // up/down
    pitch = std::clamp(pitch, -89.0f, 89.0f);  // do not let the camera flip over
}

// When the window gets focus back (for example after the screenshot tool) or the mouse comes back in,
// ignore the next mouse move. Otherwise the mouse jump turns the camera suddenly.
static void onWindowFocus(GLFWwindow*, int focused) { if (focused) ignoreNextMouseMove = true; }
static void onMouseEnter(GLFWwindow*, int entered) { if (entered) ignoreNextMouseMove = true; }

// Scroll wheel -> zoom. Smaller fov = zoom in, bigger fov = zoom out.
static void onScroll(GLFWwindow*, double, double scrollAmount) {
    fov = std::clamp(fov - float(scrollAmount) * ZOOM_STEP, 10.0f, 100.0f);
}

// Keyboard -> move the camera. We try x, y and z one by one; a bad move on one axis is undone.
static void moveCameraWithKeyboard(GLFWwindow* window, float deltaTime) {
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) glfwSetWindowShouldClose(window, true); // ESC = quit

    glm::vec3 front = getCameraFront();                              // where we look
    glm::vec3 right = glm::normalize(glm::cross(front, cameraUp));   // right side of the camera
    glm::vec3 moveDirection(0.0f);
    // is key1 OR key2 pressed?
    auto isPressed = [&](int key1, int key2) { return glfwGetKey(window, key1) == GLFW_PRESS || glfwGetKey(window, key2) == GLFW_PRESS; };
    if (isPressed(GLFW_KEY_W, GLFW_KEY_UP))    moveDirection += front;   // forward
    if (isPressed(GLFW_KEY_S, GLFW_KEY_DOWN))  moveDirection -= front;   // back
    if (isPressed(GLFW_KEY_D, GLFW_KEY_RIGHT)) moveDirection += right;   // right
    if (isPressed(GLFW_KEY_A, GLFW_KEY_LEFT))  moveDirection -= right;   // left
    if (glm::length(moveDirection) < 1e-6f) return;                      // no key pressed

    // If one frame was very slow (for example while the window is dragged), do not make one big jump:
    // a big jump could pass through a thin object. At 10 FPS or more this changes nothing.
    deltaTime = std::min(deltaTime, 0.1f);

    // normalize = same speed also when we go diagonal. deltaTime = same speed at any FPS.
    glm::vec3 step = glm::normalize(moveDirection) * MOVE_SPEED * deltaTime;
    for (int axis = 0; axis < 3; ++axis) {   // 0 = x, 1 = y, 2 = z
        glm::vec3 newPosition = cameraPosition;
        newPosition[axis] += step[axis];
        // Normal case: accept the move if the new place is OK.
        // If we are already in a bad place, accept it only if it takes us out (see isMovingOut).
        bool canMove = isCameraPositionAllowed(cameraPosition) ? isCameraPositionAllowed(newPosition)
                                                               : isMovingOut(cameraPosition, newPosition);
        if (canMove) cameraPosition = newPosition;
    }
}

// ==================== ANIMATION ====================

// Model matrix of every object for this frame. A rotating object turns by angle = speed * time.
static void updateModelMatrices(float elapsedTime, std::vector<glm::mat4>& modelMatrices) {
    modelMatrices.resize(scene.instances.size());
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& instance = scene.instances[i];
        modelMatrices[i] = instance.modelMatrix;
        if (instance.isRotating) {
            // Rotate the finished object (after its scale and rotation from the XML) around the
            // world axis, at its own place (pivot): move pivot to 0, rotate, move back.
            // Rotating AFTER the scale keeps the shape solid, also when the scale is not the same
            // on all axes (for example 3 0.5 0.5).
            glm::vec3 pivot = glm::vec3(instance.modelMatrix[3]); // where the object's own origin is in the world
            float angle = glm::radians(instance.rotationSpeed * elapsedTime);
            modelMatrices[i] = glm::translate(glm::mat4(1.0f), pivot)
                             * glm::rotate(glm::mat4(1.0f), angle, instance.rotationAxis)
                             * glm::translate(glm::mat4(1.0f), -pivot) * instance.modelMatrix;
            // Its hit box does not change: it already covers the whole turn (computeRotatingHitBox in scene.cpp).
        }
    }
}

// ==================== SHADOWS ====================

// A shadow map is a picture that stores "how far is the closest surface from the light".
// We make one layer for each directional light (a 2D texture array).
static void createShadowMap() {
    glGenFramebuffers(1, &shadowFramebuffer);
    glGenTextures(1, &shadowMapTexture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadowMapTexture);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, MAX_SHADOW_LIGHTS,
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr); // only depth, no color
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float borderColor[] = {1, 1, 1, 1}; // outside the map = far away = no shadow
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, borderColor);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer);
    glDrawBuffer(GL_NONE); // we write only depth, no color
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); // back to the screen
}

// Light matrix = "the camera of the light". A directional light is very far away and its rays
// are parallel, so we use an orthographic projection (no perspective). The box covers the whole world.
static void computeLightMatrices() {
    lightMatrices.resize(shadowLightCount);
    glm::vec3 worldCenter = (scene.worldBoundsMin + scene.worldBoundsMax) * 0.5f;
    float worldRadius = glm::length(scene.worldBoundsMax - scene.worldBoundsMin) * 0.5f; // half size of the world
    for (int i = 0; i < shadowLightCount; ++i) {
        glm::vec3 direction = scene.directionalLights[i].direction;
        glm::vec3 up = fabs(direction.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0); // up must not be parallel to the light
        glm::mat4 lightView = glm::lookAt(worldCenter - direction * worldRadius * 2.0f, worldCenter, up); // light camera far back
        glm::mat4 lightProjection = glm::ortho(-worldRadius, worldRadius, -worldRadius, worldRadius, 0.01f, worldRadius * 4.0f);
        lightMatrices[i] = lightProjection * lightView;
    }
}

// Which objects do NOT make shadows? Only the room shell: a non-collidable object with the camera inside it.
// In a closed room the ceiling would block all the light. Everything else (rotating objects too) makes shadows.
static void findShadowCasters() {
    castsShadow.assign(scene.instances.size(), true);
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& instance = scene.instances[i];
        bool isCameraInside = glm::all(glm::greaterThanEqual(scene.camera.position, instance.hitBoxMin)) &&
                              glm::all(glm::lessThanEqual(scene.camera.position, instance.hitBoxMax));
        if (!instance.collidable && isCameraInside) castsShadow[i] = false;
    }
}

// PASS 1: draw the scene from each light into the shadow map. We keep only the depth.
static void drawShadowMaps(unsigned int shadowShader, const std::vector<glm::mat4>& modelMatrices) {
    glUseProgram(shadowShader);
    glViewport(0, 0, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer); // draw into the shadow map, not the screen
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f); // push depth a little back, so a surface does not shadow itself ("shadow acne")
    for (int light = 0; light < shadowLightCount; ++light) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowMapTexture, 0, light); // layer = light number
        glClear(GL_DEPTH_BUFFER_BIT);
        setMat4(shadowShader, "lightMatrix", lightMatrices[light]);
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            if (!castsShadow[i]) continue; // the room shell does not make shadows (see findShadowCasters)
            const Mesh& mesh = scene.meshes[scene.instances[i].meshId];
            setMat4(shadowShader, "modelMatrix", modelMatrices[i]);
            glBindVertexArray(mesh.vao);
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
        }
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); // back to the screen
}

// ==================== DRAWING ====================

// Send all lights and the shadow matrices to the Phong shader.
static void sendLightsToShader(unsigned int phongShader) {
    setVec3(phongShader, "ambientLight", scene.ambientLight);
    setInt(phongShader, "pointLightCount", pointLightCount);
    for (int i = 0; i < pointLightCount; ++i) {
        std::string index = "[" + std::to_string(i) + "]";
        setVec3(phongShader, "pointLightPosition" + index, scene.pointLights[i].position);
        setVec3(phongShader, "pointLightIntensity" + index, scene.pointLights[i].intensity);
    }
    setInt(phongShader, "directionalLightCount", directionalLightCount);
    for (int i = 0; i < directionalLightCount; ++i) {
        std::string index = "[" + std::to_string(i) + "]";
        setVec3(phongShader, "directionalLightDirection" + index, scene.directionalLights[i].direction);
        setVec3(phongShader, "directionalLightIntensity" + index, scene.directionalLights[i].intensity);
    }
    setInt(phongShader, "shadowLightCount", shadowLightCount);
    for (int i = 0; i < shadowLightCount; ++i)
        setMat4(phongShader, "lightMatrix[" + std::to_string(i) + "]", lightMatrices[i]);
}

// Texture id from the XML -> OpenGL texture. 0 if it does not exist or did not load.
static unsigned int getTexture(int textureId) {
    return scene.textures.count(textureId) ? scene.textures[textureId] : 0u;
}

// Send the material colors and bind its textures. Two textures > one texture > no texture.
static void sendMaterialToShader(unsigned int phongShader, const Material& material) {
    setVec3(phongShader, "materialAmbient", material.ambient);
    setVec3(phongShader, "materialDiffuse", material.diffuse);
    setVec3(phongShader, "materialSpecular", material.specular);
    setFloat(phongShader, "phongExponent", material.phongExponent);

    unsigned int texture1 = 0, texture2 = 0;
    float textureBlend = 0.0f;
    if (getTexture(material.texture1Id) && getTexture(material.texture2Id)) {
        texture1 = getTexture(material.texture1Id);    // two textures, mixed with textureBlend
        texture2 = getTexture(material.texture2Id);
        textureBlend = material.textureBlend;
    } else {
        // One texture. If only one of the two exists, use that one. We put the same texture in both slots.
        texture1 = getTexture(material.textureId);
        if (!texture1) texture1 = getTexture(material.texture1Id);
        if (!texture1) texture1 = getTexture(material.texture2Id);
        texture2 = texture1;
    }
    bool hasTexture = texture1 != 0 && texture2 != 0;
    setInt(phongShader, "hasTexture", hasTexture ? 1 : 0);
    setFloat(phongShader, "textureFactor", hasTexture ? material.textureFactor : 0.0f);
    setFloat(phongShader, "textureBlend", textureBlend);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture1);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, texture2);
}

// PASS 2: draw the scene from the camera, with light, shadow and texture.
static void drawScene(GLFWwindow* window, unsigned int phongShader, const std::vector<glm::mat4>& modelMatrices) {
    int windowWidth, windowHeight;
    glfwGetFramebufferSize(window, &windowWidth, &windowHeight); // window size in pixels
    if (windowWidth == 0 || windowHeight == 0) return;           // window is minimized
    glViewport(0, 0, windowWidth, windowHeight);
    glClearColor(scene.backgroundColor.r, scene.backgroundColor.g, scene.backgroundColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // View matrix = where the camera is and where it looks. Projection = perspective (far things look small).
    glm::mat4 viewMatrix = glm::lookAt(cameraPosition, cameraPosition + getCameraFront(), cameraUp);
    glm::mat4 projectionMatrix = glm::perspective(glm::radians(fov), float(windowWidth) / float(windowHeight),
                                                  scene.camera.nearDistance, scene.camera.farDistance);

    glUseProgram(phongShader);
    setMat4(phongShader, "viewMatrix", viewMatrix);
    setMat4(phongShader, "projectionMatrix", projectionMatrix);
    setVec3(phongShader, "cameraPosition", cameraPosition);
    sendLightsToShader(phongShader);

    // Texture slots: 0 = texture 1, 1 = texture 2, 2 = shadow map.
    setInt(phongShader, "texture1", 0);
    setInt(phongShader, "texture2", 1);
    setInt(phongShader, "shadowMaps", 2);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadowMapTexture);

    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& instance = scene.instances[i];
        const Mesh& mesh = scene.meshes[instance.meshId];
        setMat4(phongShader, "modelMatrix", modelMatrices[i]);
        // Normal matrix = inverse transpose of the model matrix, so scaling does not break the normals.
        setMat3(phongShader, "normalMatrix", glm::transpose(glm::inverse(glm::mat3(modelMatrices[i]))));
        // Use the material from the XML; if it does not exist, use a default one.
        Material material = scene.materials.count(instance.materialId) ? scene.materials[instance.materialId] : Material();
        sendMaterialToShader(phongShader, material);

        glBindVertexArray(mesh.vao);                       // use this model's data
        glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);   // draw all its triangles
    }
}

// Show the FPS in the window title, 2 times per second.
static void showFpsInTitle(GLFWwindow* window, double now) {
    static double lastUpdateTime = now;
    static int frameCount = 0;
    frameCount++;
    if (now - lastUpdateTime >= 0.5) {
        char title[64];
        snprintf(title, sizeof(title), "PA2 - %.0f FPS", frameCount / (now - lastUpdateTime));
        glfwSetWindowTitle(window, title);
        frameCount = 0;
        lastUpdateTime = now;
    }
}

// ==================== MAIN ====================
int main(int argc, char** argv) {
    // The XML file must be given on the command line: ./pa2 scene.xml
    if (argc < 2) { std::cerr << "Kullanim: " << argv[0] << " scene.xml\n"; return 1; }

    // ---------- Window and OpenGL ----------
    if (!glfwInit()) { std::cerr << "GLFW baslatilamadi\n"; return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);                  // OpenGL 3.3
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);  // modern OpenGL only, no glBegin etc.
    glfwWindowHint(GLFW_SAMPLES, 4); // MSAA: 4 samples per pixel, smooth edges
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE); // needed on macOS
#endif

    // We open the window first, because loading the scene needs OpenGL. Later we set the size from the XML.
    GLFWwindow* window = glfwCreateWindow(1280, 720, "PA2", nullptr, nullptr);
    if (!window) { std::cerr << "Pencere acilamadi\n"; glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    if (!gladLoadGL(glfwGetProcAddress)) { std::cerr << "OpenGL yuklenemedi\n"; return 1; } // load OpenGL functions
    glfwSwapInterval(1); // VSync: wait for the screen refresh

    if (!loadScene(argv[1], scene)) return 1; // read XML, models, images

    glfwSetWindowSize(window, scene.camera.windowWidth, scene.camera.windowHeight); // imageresolution
    setupCamera();

    // ---------- Mouse and keyboard ----------
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED); // hide the mouse, FPS style
    glfwSetCursorPosCallback(window, onMouseMove);
    glfwSetScrollCallback(window, onScroll);
    glfwSetWindowFocusCallback(window, onWindowFocus);
    glfwSetCursorEnterCallback(window, onMouseEnter);

    glEnable(GL_DEPTH_TEST);  // Z-buffer: near things hide far things
    glEnable(GL_MULTISAMPLE); // turn on MSAA

    unsigned int phongShader = createShaderProgram("phong.vert", "phong.frag");    // normal drawing
    unsigned int shadowShader = createShaderProgram("shadow.vert", "shadow.frag"); // shadow map drawing

    // ---------- Lights and shadows ----------
    // How many lights we use (not more than the shader can hold).
    directionalLightCount = std::min((int)scene.directionalLights.size(), MAX_DIRECTIONAL_LIGHTS);
    pointLightCount = std::min((int)scene.pointLights.size(), MAX_POINT_LIGHTS);
    shadowLightCount = std::min(directionalLightCount, MAX_SHADOW_LIGHTS);
    if ((int)scene.directionalLights.size() > MAX_DIRECTIONAL_LIGHTS || (int)scene.pointLights.size() > MAX_POINT_LIGHTS)
        std::cerr << "Uyari: isik sayisi siniri asildi, fazlalar yok sayiliyor\n";
    createShadowMap();
    computeLightMatrices();
    findShadowCasters();

    double lastFrameTime = glfwGetTime();
    float elapsedTime = 0.0f;               // seconds since start, used for rotation
    std::vector<glm::mat4> modelMatrices;   // model matrix of every object in this frame

    // ==================== MAIN LOOP: runs every frame ====================
    while (!glfwWindowShouldClose(window)) {
        double now = glfwGetTime();
        float deltaTime = float(now - lastFrameTime); // seconds since the last frame
        lastFrameTime = now;
        elapsedTime += deltaTime;
        showFpsInTitle(window, now);

        glfwPollEvents();                                // read keyboard and mouse events
        updateModelMatrices(elapsedTime, modelMatrices); // rotate the animated objects
        moveCameraWithKeyboard(window, deltaTime);       // move the camera, with the hit test
        drawShadowMaps(shadowShader, modelMatrices);     // pass 1: shadow maps
        drawScene(window, phongShader, modelMatrices);   // pass 2: the picture on the screen

        glfwSwapBuffers(window); // show the new picture on the screen
    }

    glfwTerminate();
    return 0;
}
