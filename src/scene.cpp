// scene.cpp
// This file reads the XML file, loads the .obj models and loads the texture images.

#include "scene.h"

#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <tinyxml2.h>       // XML reader library
#include "stb_image.h"      // image reader library

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace tinyxml2;

// ==================== SMALL HELPERS ====================

// Turn a text like "1.0 2.0 3.0" into a vec3.
static glm::vec3 readVec3(const char* text) {
    glm::vec3 value(0.0f);
    if (text) { std::istringstream stream(text); stream >> value.x >> value.y >> value.z; }
    return value;
}

// Turn a text into a number. If the text is empty or wrong, return the default value (do not crash).
static float readFloat(const char* text, float defaultValue = 0.0f) {
    if (!text) return defaultValue;
    std::istringstream stream(text);
    float value;
    return (stream >> value) ? value : defaultValue;
}

// Remove spaces and new lines at the start and the end ("\n  models/a.obj \n" -> "models/a.obj").
static std::string trim(const char* text) {
    std::string s = text ? text : "";
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

// Make a vector length 1. If its length is 0, we can not do it (we would get NaN), so return the default.
static glm::vec3 safeNormalize(const glm::vec3& v, const glm::vec3& defaultValue) {
    float length = glm::length(v);
    return length > 1e-6f ? v / length : defaultValue;
}

// Get the text inside <parent><name>...</name></parent>. Returns nullptr if there is no such tag.
static const char* getChildText(XMLElement* parent, const char* name) {
    XMLElement* child = parent ? parent->FirstChildElement(name) : nullptr;
    return child ? child->GetText() : nullptr;
}

// ==================== OBJ LOADER ====================
// An .obj file is a text file. The lines we use:
//   v  = vertex position
//   vt = texture coordinate, UV
//   vn = normal, the direction the surface faces
//   f  = face, made of the corners above
// For every corner of every triangle we save 8 numbers: [x y z  nx ny nz  u v].
static bool loadObjFile(const std::string& path, Mesh& mesh) {
    std::ifstream file(path);
    if (!file) { std::cerr << "OBJ acilamadi: " << path << "\n"; return false; }

    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    std::vector<float> vertexData;                 // the final list we send to the GPU
    glm::vec3 boxMin(1e30f), boxMax(-1e30f);       // smallest and biggest x, y, z = the model's box

    // One corner of a face can be written as "v/vt/vn", "v//vn", "v/vt" or "v". Read the 3 numbers.
    struct Corner { int positionIndex = 0, uvIndex = 0, normalIndex = 0; };
    auto readCorner = [](const std::string& text) {
        Corner corner;
        size_t slash1 = text.find('/');
        corner.positionIndex = std::stoi(text.substr(0, slash1));
        if (slash1 != std::string::npos) {
            size_t slash2 = text.find('/', slash1 + 1);
            std::string uvText = text.substr(slash1 + 1, slash2 == std::string::npos ? std::string::npos : slash2 - slash1 - 1);
            if (!uvText.empty()) corner.uvIndex = std::stoi(uvText);
            if (slash2 != std::string::npos && slash2 + 1 < text.size()) corner.normalIndex = std::stoi(text.substr(slash2 + 1));
        }
        return corner;
    };
    // OBJ numbers start from 1, C++ starts from 0. A negative number counts from the end.
    auto toZeroBased = [](int index, size_t listSize) { return index > 0 ? index - 1 : (int)listSize + index; };
    auto isInList = [](int index, size_t listSize) { return index >= 0 && index < (int)listSize; };

    std::string line;
    while (std::getline(file, line)) {
        std::istringstream stream(line);
        std::string lineType;
        stream >> lineType;   // first word of the line
        if (lineType == "v")       { glm::vec3 p; stream >> p.x >> p.y >> p.z; positions.push_back(p); }
        else if (lineType == "vt") { glm::vec2 t; stream >> t.x >> t.y; uvs.push_back(t); }
        else if (lineType == "vn") { glm::vec3 n; stream >> n.x >> n.y >> n.z; normals.push_back(n); }
        else if (lineType == "f") {
            std::vector<Corner> corners;
            std::string word;
            while (stream >> word) corners.push_back(readCorner(word));
            // OpenGL draws triangles. A face with more corners is cut like a fan: (0,1,2), (0,2,3), ...
            for (size_t k = 1; k + 1 < corners.size(); ++k) {
                Corner triangle[3] = {corners[0], corners[k], corners[k + 1]};
                glm::vec3 p[3];
                bool isValidFace = true;
                for (int j = 0; j < 3; ++j) {
                    int index = toZeroBased(triangle[j].positionIndex, positions.size());
                    if (!isInList(index, positions.size())) { isValidFace = false; break; }
                    p[j] = positions[index];
                }
                if (!isValidFace) continue; // a broken face, skip it
                // If the file has no normal, calculate the face normal with a cross product.
                glm::vec3 faceNormal = safeNormalize(glm::cross(p[1] - p[0], p[2] - p[0]), glm::vec3(0, 1, 0));
                for (int j = 0; j < 3; ++j) {
                    int normalIndex = toZeroBased(triangle[j].normalIndex, normals.size());
                    int uvIndex = toZeroBased(triangle[j].uvIndex, uvs.size());
                    glm::vec3 n = (triangle[j].normalIndex && isInList(normalIndex, normals.size())) ? normals[normalIndex] : faceNormal;
                    glm::vec2 uv = (triangle[j].uvIndex && isInList(uvIndex, uvs.size())) ? uvs[uvIndex] : glm::vec2(0.0f); // no UV -> (0,0)
                    vertexData.insert(vertexData.end(), {p[j].x, p[j].y, p[j].z, n.x, n.y, n.z, uv.x, uv.y});
                    boxMin = glm::min(boxMin, p[j]);   // update the box
                    boxMax = glm::max(boxMax, p[j]);
                }
            }
        }
    }
    if (vertexData.empty()) { std::cerr << "OBJ bos: " << path << "\n"; return false; }

    mesh.vertexCount = (int)vertexData.size() / 8; // 8 numbers per corner
    mesh.localBoxMin = boxMin;
    mesh.localBoxMax = boxMax;

    // Send the data to the GPU
    // VBO = the data itself. VAO = the description: "which numbers are position, normal, UV".
    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vbo);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, vertexData.size() * sizeof(float), vertexData.data(), GL_STATIC_DRAW);
    GLsizei stride = 8 * sizeof(float); // jump 8 numbers to reach the next corner
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);                   // location 0 = position, numbers 0-2
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float))); // location 1 = normal, numbers 3-5
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float))); // location 2 = UV, numbers 6-7
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    return true;
}

// ==================== TEXTURE LOADER ====================
static unsigned int loadTexture(const std::string& path) {
    // In OpenGL, UV (0,0) is the BOTTOM-left corner. In image files it is the TOP-left. So we flip the image.
    stbi_set_flip_vertically_on_load(true);
    int width, height, channels;
    unsigned char* pixels = stbi_load(path.c_str(), &width, &height, &channels, 4); // 4 = always read as RGBA
    if (!pixels) { std::cerr << "Doku yuklenemedi: " << path << "\n"; return 0; }

    unsigned int texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels); // send the image to the GPU
    glGenerateMipmap(GL_TEXTURE_2D); // small copies of the image for far away surfaces
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   // if UV > 1, repeat the image
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); // smooth when far
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);               // smooth when near
    stbi_image_free(pixels); // the GPU has a copy now, free the memory
    return texture;
}

// ==================== HIT BOX ====================

// Corner number i (0..7) of the mesh's own box. The 3 bits of i choose min or max for x, y and z.
static glm::vec3 getBoxCorner(const Mesh& mesh, int i) {
    return glm::vec3((i & 1) ? mesh.localBoxMax.x : mesh.localBoxMin.x,
                     (i & 2) ? mesh.localBoxMax.y : mesh.localBoxMin.y,
                     (i & 4) ? mesh.localBoxMax.z : mesh.localBoxMin.z);
}

// Take the 8 corners of the model's own box, move them with the matrix into the world,
// then take the smallest and biggest x, y, z. The result is a box that stands straight in the world (AABB).
void computeHitBox(const Mesh& mesh, const glm::mat4& modelMatrix, glm::vec3& boxMin, glm::vec3& boxMax) {
    boxMin = glm::vec3(1e30f);
    boxMax = glm::vec3(-1e30f);
    for (int i = 0; i < 8; ++i) {
        glm::vec3 worldCorner = glm::vec3(modelMatrix * glm::vec4(getBoxCorner(mesh, i), 1.0f));
        boxMin = glm::min(boxMin, worldCorner);
        boxMax = glm::max(boxMax, worldCorner);
    }
}

// Hit box of a ROTATING object: the box covers every place the object can turn to.
// The object turns around the axis through its pivot (see updateModelMatrices in main.cpp).
// Each of the 8 corners then moves on a circle:
//   circleCenter = the point on the axis next to the corner, radius = distance from the corner to it.
// The box of a circle has half size radius * sqrt(1 - axis_i^2) on world axis i
// (0 on the rotation axis itself, radius on the axes that are 90 degrees to it).
// We compute this box only once, so the object can never turn into the camera.
void computeRotatingHitBox(const Mesh& mesh, const glm::mat4& modelMatrix, const glm::vec3& rotationAxis,
                           glm::vec3& boxMin, glm::vec3& boxMax) {
    glm::vec3 pivot = glm::vec3(modelMatrix[3]); // the same pivot as the animation in main.cpp
    boxMin = glm::vec3(1e30f);
    boxMax = glm::vec3(-1e30f);
    for (int i = 0; i < 8; ++i) {
        glm::vec3 worldCorner = glm::vec3(modelMatrix * glm::vec4(getBoxCorner(mesh, i), 1.0f));
        glm::vec3 circleCenter = pivot + rotationAxis * glm::dot(worldCorner - pivot, rotationAxis);
        float radius = glm::length(worldCorner - circleCenter);
        glm::vec3 halfSize = radius * glm::sqrt(glm::max(glm::vec3(1.0f) - rotationAxis * rotationAxis, glm::vec3(0.0f)));
        boxMin = glm::min(boxMin, circleCenter - halfSize);
        boxMax = glm::max(boxMax, circleCenter + halfSize);
    }
}

// ==================== LOAD THE SCENE ====================
bool loadScene(const std::string& xmlPath, Scene& scene) {
    XMLDocument document;
    if (document.LoadFile(xmlPath.c_str()) != XML_SUCCESS) {
        std::cerr << "XML okunamadi: " << xmlPath << "\n";
        return false;
    }
    XMLElement* root = document.FirstChildElement("scene");
    if (!root) { std::cerr << "<scene> etiketi yok\n"; return false; }

    // File paths in the XML are relative to the XML's own folder.
    std::filesystem::path xmlFolder = std::filesystem::absolute(xmlPath).parent_path();

    // ---------- Background and world bounds ----------
    if (const char* text = getChildText(root, "background")) scene.backgroundColor = readVec3(text) / 255.0f; // 0-255 -> 0-1
    if (XMLElement* bounds = root->FirstChildElement("worldbounds")) {
        scene.worldBoundsMin = readVec3(getChildText(bounds, "min"));
        scene.worldBoundsMax = readVec3(getChildText(bounds, "max"));
    }

    // ---------- Camera ----------
    if (XMLElement* cameraTag = root->FirstChildElement("camera")) {
        Camera& camera = scene.camera;
        if (const char* text = getChildText(cameraTag, "position")) camera.position = readVec3(text);
        if (const char* text = getChildText(cameraTag, "gaze")) camera.gaze = safeNormalize(readVec3(text), glm::vec3(0, 0, -1));
        if (const char* text = getChildText(cameraTag, "up")) camera.up = safeNormalize(readVec3(text), glm::vec3(0, 1, 0));
        camera.fov = readFloat(getChildText(cameraTag, "fov"), camera.fov);
        camera.nearDistance = readFloat(getChildText(cameraTag, "neardistance"), camera.nearDistance);
        camera.farDistance = readFloat(getChildText(cameraTag, "fardistance"), camera.farDistance);
        if (const char* text = getChildText(cameraTag, "imageresolution")) {
            std::istringstream stream(text); stream >> camera.windowWidth >> camera.windowHeight;
        }
    }

    // ---------- Lights ----------
    if (XMLElement* lights = root->FirstChildElement("lights")) {
        if (const char* text = getChildText(lights, "ambientlight")) scene.ambientLight = readVec3(text);
        for (XMLElement* tag = lights->FirstChildElement("pointlight"); tag; tag = tag->NextSiblingElement("pointlight"))
            scene.pointLights.push_back({readVec3(getChildText(tag, "position")), readVec3(getChildText(tag, "intensity"))});
        for (XMLElement* tag = lights->FirstChildElement("directionallight"); tag; tag = tag->NextSiblingElement("directionallight"))
            scene.directionalLights.push_back({safeNormalize(readVec3(getChildText(tag, "direction")), glm::vec3(0, -1, 0)),
                                               readVec3(getChildText(tag, "intensity"))});
    }

    // ---------- Textures ----------
    if (XMLElement* textures = root->FirstChildElement("textures"))
        for (XMLElement* tag = textures->FirstChildElement("texture"); tag; tag = tag->NextSiblingElement("texture"))
            if (!trim(tag->GetText()).empty()) {
                unsigned int texture = loadTexture((xmlFolder / trim(tag->GetText())).string());
                if (texture) scene.textures[tag->IntAttribute("id")] = texture; // if it did not load, the material is drawn without it
            }

    // ---------- Materials ----------
    if (XMLElement* materials = root->FirstChildElement("materials"))
        for (XMLElement* tag = materials->FirstChildElement("material"); tag; tag = tag->NextSiblingElement("material")) {
            Material material;
            if (const char* text = getChildText(tag, "ambient")) material.ambient = readVec3(text);
            if (const char* text = getChildText(tag, "diffuse")) material.diffuse = readVec3(text);
            if (const char* text = getChildText(tag, "specular")) material.specular = readVec3(text);
            material.phongExponent = readFloat(getChildText(tag, "phongexponent"), 1.0f);
            if (const char* text = getChildText(tag, "mirrorreflectance")) material.mirrorReflectance = readVec3(text);
            material.textureFactor = readFloat(getChildText(tag, "texturefactor"), 0.0f);
            material.textureId = (int)readFloat(getChildText(tag, "textureid"), 0);   // 0 = no texture
            material.texture1Id = (int)readFloat(getChildText(tag, "texture1id"), 0);
            material.texture2Id = (int)readFloat(getChildText(tag, "texture2id"), 0);
            material.textureBlend = readFloat(getChildText(tag, "textureblend"), 0.0f);
            scene.materials[tag->IntAttribute("id")] = material;
        }

    // ---------- Transformations ----------
    // We save each one with a name like "t1", "s2", "r1", so the instances can find them.
    std::map<std::string, glm::mat4> transformationsByName;
    if (XMLElement* transformations = root->FirstChildElement("transformations")) {
        for (XMLElement* tag = transformations->FirstChildElement(); tag; tag = tag->NextSiblingElement()) {
            std::string tagName = tag->Name();
            std::string id = std::to_string(tag->IntAttribute("id"));
            std::istringstream stream(tag->GetText() ? tag->GetText() : "");
            if (tagName == "translation") {        // move
                glm::vec3 move; stream >> move.x >> move.y >> move.z;
                transformationsByName["t" + id] = glm::translate(glm::mat4(1.0f), move);
            } else if (tagName == "scaling") {     // make bigger/smaller
                glm::vec3 scale; stream >> scale.x >> scale.y >> scale.z;
                transformationsByName["s" + id] = glm::scale(glm::mat4(1.0f), scale);
            } else if (tagName == "rotation") {    // turn: angle in degrees + axis
                float angle; glm::vec3 axis; stream >> angle >> axis.x >> axis.y >> axis.z;
                transformationsByName["r" + id] = glm::rotate(glm::mat4(1.0f), glm::radians(angle), safeNormalize(axis, glm::vec3(0, 1, 0)));
            }
        }
    }

    // ---------- Objects: first meshes, then instances ----------
    XMLElement* objects = root->FirstChildElement("objects");
    if (!objects) { std::cerr << "<objects> yok\n"; return false; }

    // A mesh = one .obj file, loaded only once.
    for (XMLElement* tag = objects->FirstChildElement("mesh"); tag; tag = tag->NextSiblingElement("mesh")) {
        Mesh mesh;
        mesh.materialId = (int)readFloat(getChildText(tag, "materialid"), 0);
        std::string objPath = trim(getChildText(tag, "objfile"));
        // If the file can not be loaded, skip this mesh, but still open the rest of the scene.
        if (objPath.empty() || !loadObjFile((xmlFolder / objPath).string(), mesh)) {
            std::cerr << "Mesh atlandi: id " << tag->IntAttribute("id") << "\n";
            continue;
        }
        scene.meshes[tag->IntAttribute("id")] = mesh;
    }

    // An instance = one copy of a mesh in the scene, with its own place, size and turn.
    for (XMLElement* tag = objects->FirstChildElement("instance"); tag; tag = tag->NextSiblingElement("instance")) {
        Instance instance;
        instance.meshId = (int)readFloat(getChildText(tag, "basemeshid"), 0);
        if (!scene.meshes.count(instance.meshId)) { std::cerr << "Instance atlandi, bilinmeyen mesh: " << instance.meshId << "\n"; continue; }
        const Mesh& mesh = scene.meshes[instance.meshId];
        // If the instance has no material, use the mesh's material.
        instance.materialId = (int)readFloat(getChildText(tag, "materialid"), (float)mesh.materialId);

        // "t1 r1 s1" -> M = T1 * R1 * S1. We multiply left to right. On a point this works right to left:
        // first scale, then rotate, then move.
        if (const char* text = getChildText(tag, "transformations")) {
            std::istringstream stream(text);
            std::string name;
            while (stream >> name) {
                if (transformationsByName.count(name)) instance.modelMatrix = instance.modelMatrix * transformationsByName[name];
                else std::cerr << "Bilinmeyen donusum: " << name << "\n";
            }
        }

        // collidable: default is true. "false", "False", "FALSE" and "0" mean false.
        if (const char* text = getChildText(tag, "collidable")) {
            std::string value = trim(text);
            for (char& letter : value) letter = (char)tolower(letter);   // make it lowercase
            instance.collidable = !(value == "false" || value == "0");
        }

        // animation: keep turning around "axis" at "speed" degrees per second.
        if (XMLElement* animation = tag->FirstChildElement("animation")) {
            instance.isRotating = true;
            instance.rotationAxis = safeNormalize(readVec3(getChildText(animation, "axis")), glm::vec3(0, 1, 0));
            instance.rotationSpeed = readFloat(getChildText(animation, "speed"), 0.0f);
        }

        // Hit box, computed once with the start matrix. A rotating object gets a bigger box
        // that covers its whole turn, so it can not turn into the camera.
        if (instance.isRotating) computeRotatingHitBox(mesh, instance.modelMatrix, instance.rotationAxis, instance.hitBoxMin, instance.hitBoxMax);
        else                     computeHitBox(mesh, instance.modelMatrix, instance.hitBoxMin, instance.hitBoxMax);
        scene.instances.push_back(instance);
    }

    std::cout << "Sahne yuklendi: " << scene.meshes.size() << " mesh, "
              << scene.instances.size() << " instance, "
              << scene.pointLights.size() + scene.directionalLights.size() << " isik" << std::endl;
    return true;
}
