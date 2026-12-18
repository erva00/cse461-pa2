// scene.h
// The data we read from the XML scene file is kept in these structs.
#pragma once
#include <glm/glm.hpp>
#include <map>
#include <string>
#include <vector>

// Start values of the camera (from <camera> in the XML).
struct Camera {
    glm::vec3 position{0, 1.7f, 6};
    glm::vec3 gaze{0, 0, -1};        // the direction the camera looks at
    glm::vec3 up{0, 1, 0};
    float fov = 60.0f;               // vertical field of view, in degrees
    float nearDistance = 0.1f;
    float farDistance = 100.0f;
    int windowWidth = 1280;          // imageresolution
    int windowHeight = 720;
};

// A point light shines from a point to all sides. A directional light is like the sun: same direction everywhere.
struct PointLight       { glm::vec3 position, intensity; };
struct DirectionalLight { glm::vec3 direction, intensity; };

// How a surface looks: its colors for Blinn-Phong and its textures.
struct Material {
    glm::vec3 ambient{0.2f};         // ka
    glm::vec3 diffuse{0.8f};         // kd
    glm::vec3 specular{0.0f};        // ks
    float phongExponent = 1.0f;      // bigger = smaller and sharper shine
    glm::vec3 mirrorReflectance{0.0f}; // read only to match PA1, not used here
    float textureFactor = 0.0f;      // t: how much texture vs. lit color in the final color
    int textureId = 0;               // one texture (0 = none)
    int texture1Id = 0;              // two textures to mix
    int texture2Id = 0;
    float textureBlend = 0.0f;       // alpha: how much of texture 2 vs. texture 1
};

// A mesh = one model loaded from an .obj file and sent to the GPU. It is loaded only once.
struct Mesh {
    int materialId = 0;              // default material of this mesh
    unsigned int vao = 0;            // VAO = how to read the vertex data
    unsigned int vbo = 0;            // VBO = the vertex data on the GPU
    int vertexCount = 0;             // how many vertices to draw
    glm::vec3 localBoxMin{0.0f};     // the box around the model, in the model's own coordinates
    glm::vec3 localBoxMax{0.0f};
};

// An instance = one copy of a mesh placed in the scene. Many instances can use the same mesh.
struct Instance {
    int meshId = 0;
    int materialId = 0;
    glm::mat4 modelMatrix{1.0f};     // start model matrix (M = T * R * S)
    bool collidable = true;          // can the camera hit it?
    bool isRotating = false;         // does it have <animation>?
    glm::vec3 rotationAxis{0, 1, 0};
    float rotationSpeed = 0.0f;      // degrees per second
    glm::vec3 hitBoxMin{0.0f};       // hit box in world coordinates
    glm::vec3 hitBoxMax{0.0f};
};

// Everything in the scene.
struct Scene {
    glm::vec3 backgroundColor{0.0f}; // already changed from 0-255 to 0-1
    glm::vec3 worldBoundsMin{-10, 0, -10}; // the camera must stay inside this box
    glm::vec3 worldBoundsMax{10, 6, 10};
    Camera camera;
    glm::vec3 ambientLight{0.0f};
    std::vector<PointLight> pointLights;
    std::vector<DirectionalLight> directionalLights;
    std::map<int, unsigned int> textures; // texture id in the XML -> OpenGL texture
    std::map<int, Material> materials;
    std::map<int, Mesh> meshes;
    std::vector<Instance> instances;
};

// Hit box of a normal object: moves the 8 corners of the mesh's own box with the matrix
// and returns the world box (smallest and biggest x, y, z).
void computeHitBox(const Mesh& mesh, const glm::mat4& modelMatrix, glm::vec3& boxMin, glm::vec3& boxMax);

// Hit box of a rotating object: covers the object at every angle of its turn around the axis.
void computeRotatingHitBox(const Mesh& mesh, const glm::mat4& modelMatrix, const glm::vec3& rotationAxis,
                           glm::vec3& boxMin, glm::vec3& boxMax);

// Reads the XML and loads the .obj files and images. Returns false if it fails.
bool loadScene(const std::string& xmlPath, Scene& scene);
