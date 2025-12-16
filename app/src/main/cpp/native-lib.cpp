#include <jni.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <string>
#include <vector>
#include <sstream>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>

#include "includes/glm/glm.hpp"
#include "includes/glm/gtc/matrix_transform.hpp"
#include "includes/glm/gtc/type_ptr.hpp"

#define TINYOBJLOADER_IMPLEMENTATION
#include "includes/tiny_obj_loader.h"

#define STB_IMAGE_IMPLEMENTATION
#include "includes/stb_image.h"

#define LOG_TAG "NativeEngine"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

const char* VERTEX_SHADER_SRC = R"shader(#version 300 es
    layout (location = 0) in vec3 aPos;
    layout (location = 1) in vec3 aNormal;
    layout (location = 2) in vec2 aTexCoords;
    layout (location = 3) in vec3 aTangent;

    uniform mat4 u_Model;
    uniform mat4 u_View;
    uniform mat4 u_Projection;

    out vec2 TexCoords;
    out vec3 FragPos;
    out mat3 TBN;

    void main() {
        FragPos = vec3(u_Model * vec4(aPos, 1.0));
        TexCoords = aTexCoords;

        vec3 T = normalize(vec3(u_Model * vec4(aTangent, 0.0)));
        vec3 N = normalize(vec3(u_Model * vec4(aNormal, 0.0)));

        T = normalize(T - dot(T, N) * N);
        vec3 B = cross(N, T);

        TBN = mat3(T, B, N);

        gl_Position = u_Projection * u_View * vec4(FragPos, 1.0);
    }
)shader";

const char* FRAGMENT_SHADER_SRC = R"shader(#version 300 es
    precision mediump float;

    out vec4 FragColor;

    in vec2 TexCoords;
    in vec3 FragPos;
    in mat3 TBN;

    // Textures
    uniform sampler2D texture_diffuse;
    uniform sampler2D texture_specular;
    uniform sampler2D texture_normal;

    // Light and Camera
    uniform vec3 u_LightPos;
    uniform vec3 u_LightColor;
    uniform vec3 u_ViewPos;

    void main() {

        vec3 normal = texture(texture_normal, TexCoords).rgb;
        normal = normal * 2.0 - 1.0;
        normal = normalize(TBN * normal);


        vec3 color = texture(texture_diffuse, TexCoords).rgb;

        // Ambient
        vec3 ambient = 0.1 * color;

        // Diffuse
        vec3 lightDir = normalize(u_LightPos - FragPos);
        float diff = max(dot(normal, lightDir), 0.0);
        vec3 diffuse = diff * color * u_LightColor;

        // Specular
        vec3 viewDir = normalize(u_ViewPos - FragPos);
        vec3 reflectDir = reflect(-lightDir, normal);
        float spec = pow(max(dot(viewDir, reflectDir), 0.0), 32.0);
        float specularStrength = texture(texture_specular, TexCoords).r;
        vec3 specular = specularStrength * spec * u_LightColor;

        float distance = length(u_LightPos - FragPos);
        float attenuation = 1.0 / (1.0 + 0.09 * distance + 0.032 * (distance * distance));

        ambient *= attenuation;
        diffuse *= attenuation;
        specular *= attenuation;

        vec3 result = ambient + diffuse + specular;
        FragColor = vec4(result, 1.0);
    }
)shader";

AAssetManager* g_AssetManager = nullptr;
std::vector<float> g_ModelVertices;
int g_VertexCount = 0;

GLuint g_ShaderProgram = 0;
GLuint g_VAO = 0;
GLuint g_VBO = 0;

// Texture Ids
GLuint g_DiffTextureID = 0;
GLuint g_SpecTextureID = 0;
GLuint g_NormTextureID = 0;

// Uniform Locations
GLint g_ModelLoc, g_ViewLoc, g_ProjLoc;
GLint g_LightPosLoc, g_LightColorLoc, g_ViewPosLoc;

float g_RotationAngle = 0.0f;
glm::mat4 g_ProjectionMatrix;

glm::vec3 calculateTangent(glm::vec3 pos1, glm::vec3 pos2, glm::vec3 pos3, glm::vec2 uv1, glm::vec2 uv2, glm::vec2 uv3) {
    glm::vec3 edge1 = pos2 - pos1;
    glm::vec3 edge2 = pos3 - pos1;
    glm::vec2 deltaUV1 = uv2 - uv1;
    glm::vec2 deltaUV2 = uv3 - uv1;

    float f = 1.0f / (deltaUV1.x * deltaUV2.y - deltaUV2.x * deltaUV1.y);

    glm::vec3 tangent;
    tangent.x = f * (deltaUV2.y * edge1.x - deltaUV1.y * edge2.x);
    tangent.y = f * (deltaUV2.y * edge1.y - deltaUV1.y * edge2.y);
    tangent.z = f * (deltaUV2.y * edge1.z - deltaUV1.y * edge2.z);

    return glm::normalize(tangent);
}

GLuint LoadShader(GLenum type, const char* shaderSrc) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &shaderSrc, NULL);
    glCompileShader(shader);
    GLint compiled;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        GLint infoLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &infoLen);
        if (infoLen > 1) {
            char* infoLog = (char*)malloc(sizeof(char) * infoLen);
            glGetShaderInfoLog(shader, infoLen, NULL, infoLog);
            LOGE("Shader Derleme Hatası: %s", infoLog);
            free(infoLog);
        }
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint LoadTextureFromAssets(const char* filename) {
    if (!g_AssetManager) return 0;
    AAsset* asset = AAssetManager_open(g_AssetManager, filename, AASSET_MODE_BUFFER);
    if (!asset) { LOGE("Texture bulunamadı: %s", filename); return 0; }

    off_t length = AAsset_getLength(asset);
    std::vector<unsigned char> buffer(length);
    AAsset_read(asset, buffer.data(), length);
    AAsset_close(asset);

    int width, height, nrChannels;
    stbi_set_flip_vertically_on_load(true);
    unsigned char* data = stbi_load_from_memory(buffer.data(), length, &width, &height, &nrChannels, 0);

    if (!data) { LOGE("Texture decode edilemedi: %s", filename); return 0; }

    GLuint textureID;
    glGenTextures(1, &textureID);
    glBindTexture(GL_TEXTURE_2D, textureID);

    GLenum format = (nrChannels == 4) ? GL_RGBA : GL_RGB;
    glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, format, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    stbi_image_free(data);
    LOGI("Texture yüklendi: %s", filename);
    return textureID;
}

bool LoadModelFromAssets(const char* filename) {
    if (!g_AssetManager) { LOGE("AssetManager NULL!"); return false; }
    AAsset* asset = AAssetManager_open(g_AssetManager, filename, AASSET_MODE_BUFFER);
    if (!asset) { LOGE("Model not found: %s", filename); return false; }

    off_t length = AAsset_getLength(asset);
    std::vector<char> buffer(length);
    AAsset_read(asset, buffer.data(), length);
    AAsset_close(asset);

    std::string content(buffer.begin(), buffer.end());
    std::stringstream stream(content);

    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warn, err;

    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, &stream)) {
        LOGE("Model parse error: %s", err.c_str());
        return false;
    }

    g_ModelVertices.clear();

    for (const auto& shape : shapes) {
        for (size_t i = 0; i < shape.mesh.indices.size(); i += 3) {
            tinyobj::index_t idx0 = shape.mesh.indices[i];
            tinyobj::index_t idx1 = shape.mesh.indices[i+1];
            tinyobj::index_t idx2 = shape.mesh.indices[i+2];

            // Pozitions
            glm::vec3 pos1(attrib.vertices[3*idx0.vertex_index+0], attrib.vertices[3*idx0.vertex_index+1], attrib.vertices[3*idx0.vertex_index+2]);
            glm::vec3 pos2(attrib.vertices[3*idx1.vertex_index+0], attrib.vertices[3*idx1.vertex_index+1], attrib.vertices[3*idx1.vertex_index+2]);
            glm::vec3 pos3(attrib.vertices[3*idx2.vertex_index+0], attrib.vertices[3*idx2.vertex_index+1], attrib.vertices[3*idx2.vertex_index+2]);

            // UVs
            glm::vec2 uv1(0), uv2(0), uv3(0);
            if (idx0.texcoord_index >= 0) uv1 = glm::vec2(attrib.texcoords[2*idx0.texcoord_index+0], attrib.texcoords[2*idx0.texcoord_index+1]);
            if (idx1.texcoord_index >= 0) uv2 = glm::vec2(attrib.texcoords[2*idx1.texcoord_index+0], attrib.texcoords[2*idx1.texcoord_index+1]);
            if (idx2.texcoord_index >= 0) uv3 = glm::vec2(attrib.texcoords[2*idx2.texcoord_index+0], attrib.texcoords[2*idx2.texcoord_index+1]);

            // Normals
            glm::vec3 norm1(0), norm2(0), norm3(0);
            if (idx0.normal_index >= 0) norm1 = glm::vec3(attrib.normals[3*idx0.normal_index+0], attrib.normals[3*idx0.normal_index+1], attrib.normals[3*idx0.normal_index+2]);
            if (idx1.normal_index >= 0) norm2 = glm::vec3(attrib.normals[3*idx1.normal_index+0], attrib.normals[3*idx1.normal_index+1], attrib.normals[3*idx1.normal_index+2]);
            if (idx2.normal_index >= 0) norm3 = glm::vec3(attrib.normals[3*idx2.normal_index+0], attrib.normals[3*idx2.normal_index+1], attrib.normals[3*idx2.normal_index+2]);

            glm::vec3 tangent = calculateTangent(pos1, pos2, pos3, uv1, uv2, uv3);

            auto addVertex = [&](glm::vec3 p, glm::vec3 n, glm::vec2 u, glm::vec3 t) {
                g_ModelVertices.insert(g_ModelVertices.end(), {p.x, p.y, p.z});
                g_ModelVertices.insert(g_ModelVertices.end(), {n.x, n.y, n.z});
                g_ModelVertices.insert(g_ModelVertices.end(), {u.x, u.y});
                g_ModelVertices.insert(g_ModelVertices.end(), {t.x, t.y, t.z});
            };

            addVertex(pos1, norm1, uv1, tangent);
            addVertex(pos2, norm2, uv2, tangent);
            addVertex(pos3, norm3, uv3, tangent);
        }
    }

    g_VertexCount = g_ModelVertices.size() / 11;
    LOGI("Model yüklendi: %s (Vertex: %d)", filename, g_VertexCount);
    return true;
}

extern "C" {

JNIEXPORT void JNICALL
Java_com_example_renderproject_MainActivity_initAssetManager(JNIEnv* env, jobject, jobject mgr) {
    g_AssetManager = AAssetManager_fromJava(env, mgr);
}

JNIEXPORT void JNICALL
Java_com_example_renderproject_GLRenderer_nativeOnSurfaceCreated(JNIEnv* env, jobject) {
    LoadModelFromAssets("backpack.obj");
    g_DiffTextureID = LoadTextureFromAssets("diffuse.jpg");
    g_SpecTextureID = LoadTextureFromAssets("specular.jpg");
    g_NormTextureID = LoadTextureFromAssets("normal.jpg");

    GLuint vShader = LoadShader(GL_VERTEX_SHADER, VERTEX_SHADER_SRC);
    GLuint fShader = LoadShader(GL_FRAGMENT_SHADER, FRAGMENT_SHADER_SRC);
    g_ShaderProgram = glCreateProgram();
    glAttachShader(g_ShaderProgram, vShader);
    glAttachShader(g_ShaderProgram, fShader);
    glLinkProgram(g_ShaderProgram);
    glDeleteShader(vShader);
    glDeleteShader(fShader);

    g_ModelLoc = glGetUniformLocation(g_ShaderProgram, "u_Model");
    g_ViewLoc = glGetUniformLocation(g_ShaderProgram, "u_View");
    g_ProjLoc = glGetUniformLocation(g_ShaderProgram, "u_Projection");
    g_LightPosLoc = glGetUniformLocation(g_ShaderProgram, "u_LightPos");
    g_LightColorLoc = glGetUniformLocation(g_ShaderProgram, "u_LightColor");
    g_ViewPosLoc = glGetUniformLocation(g_ShaderProgram, "u_ViewPos");

    glUseProgram(g_ShaderProgram);
    glUniform1i(glGetUniformLocation(g_ShaderProgram, "texture_diffuse"), 0);
    glUniform1i(glGetUniformLocation(g_ShaderProgram, "texture_specular"), 1);
    glUniform1i(glGetUniformLocation(g_ShaderProgram, "texture_normal"), 2);

    glGenVertexArrays(1, &g_VAO);
    glGenBuffers(1, &g_VBO);

    glBindVertexArray(g_VAO);
    glBindBuffer(GL_ARRAY_BUFFER, g_VBO);

    if (g_VertexCount > 0) {
        glBufferData(GL_ARRAY_BUFFER, g_ModelVertices.size() * sizeof(float), g_ModelVertices.data(), GL_STATIC_DRAW);
    }

    int stride = 11 * sizeof(float);

    // Pos (0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(0);
    // Norm (1)
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    // UV (2)
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    // Tangent (3)
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
    glEnableVertexAttribArray(3);

    glBindVertexArray(0);

    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glEnable(GL_DEPTH_TEST);
}

JNIEXPORT void JNICALL
Java_com_example_renderproject_GLRenderer_nativeOnSurfaceChanged(JNIEnv* env, jobject, jint width, jint height) {
    glViewport(0, 0, width, height);
    float aspectRatio = (float)width / (float)height;
    g_ProjectionMatrix = glm::perspective(glm::radians(45.0f), aspectRatio, 0.1f, 100.0f);
}

JNIEXPORT void JNICALL
Java_com_example_renderproject_GLRenderer_nativeOnDrawFrame(JNIEnv* env, jobject) {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUseProgram(g_ShaderProgram);

    g_RotationAngle += 0.5f;

    float time = g_RotationAngle * 0.05f;
    glm::vec3 lightPos(sin(time) * 3.0f, 2.0f, cos(time) * 3.0f);
    glm::vec3 camPos(0.0f, 0.0f, 7.0f);

    glUniform3f(g_LightPosLoc, lightPos.x, lightPos.y, lightPos.z);
    glUniform3f(g_LightColorLoc, 1.0f, 1.0f, 1.0f);
    glUniform3f(g_ViewPosLoc, camPos.x, camPos.y, camPos.z);

    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g_DiffTextureID);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, g_SpecTextureID);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, g_NormTextureID);

    glm::mat4 model = glm::mat4(1.0f);
    model = glm::translate(model, glm::vec3(0.0f, -1.0f, 0.0f));
    model = glm::rotate(model, glm::radians(g_RotationAngle), glm::vec3(0.0f, 1.0f, 0.0f));
    model = glm::scale(model, glm::vec3(0.5f, 0.5f, 0.5f));

    glm::mat4 view = glm::lookAt(camPos, glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    glUniformMatrix4fv(g_ModelLoc, 1, GL_FALSE, glm::value_ptr(model));
    glUniformMatrix4fv(g_ViewLoc, 1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(g_ProjLoc, 1, GL_FALSE, glm::value_ptr(g_ProjectionMatrix));

    glBindVertexArray(g_VAO);
    if (g_VertexCount > 0) {
        glDrawArrays(GL_TRIANGLES, 0, g_VertexCount);
    }
    glBindVertexArray(0);
}

} // extern "C"