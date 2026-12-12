#pragma once

#include <cstdint>
#include <string>
#include <vulkan/vulkan.h>

struct GLFWwindow;

struct UIState
{
    // Panel 0: Header Bar
    bool requestResetView  = false;
    bool showLayersPanel   = true;
    bool showTimelinePanel = true;

    // Panel 1: Left Layers & Display Settings (9-bit bitmask)
    uint32_t activeLayerMask = 0x1FFu;
    float    particleSize    = 2.5f;
    float    opacity         = 0.75f;
    int      colorMapMode    = 0; // 0 = Temp, 1 = WindSpeed, 2 = Humidity, 3 = LatentHeat

    // Panel 5: Bottom Spatio-Temporal Timeline & Playback
    std::string simTimestamp  = "2025-05-20 12:00:00 UTC";
    bool        isPlaying     = false;
    bool        loopPlayback  = true;
    int         currentFrame  = 0;
    int         totalFrames   = 50;
    float       alpha         = 0.0f;
    float       playbackSpeed = 1.0f;
    float       secondsPerFrame = 10.0f;
    double      simulationTime = 0.0; // represents the timestamp currently being displayed.

    // Seek request handled by drawingIn3D.cpp
    bool        requestSeek     = false;
    int         seekTargetFrame = 0;
};

class UIManager
{
private:
    VkDevice         device          = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool  = VK_NULL_HANDLE;
    bool             initialized     = false;
    bool             useLinearColors = false;

    void applyTheme();
    void drawHeaderBar(UIState& state, float fps);
    void drawLayersPanel(UIState& state, float topY, float bottomH, float leftW);
    void drawTimelinePanel(UIState& state, float bottomH);

public:
    UIManager(
        GLFWwindow*      window,
        VkInstance       instance,
        VkPhysicalDevice physicalDevice,
        VkDevice         device,
        uint32_t         graphicsFamily,
        VkQueue          graphicsQueue,
        uint32_t         swapchainImageCount,
        VkFormat         colorFormat,
        VkFormat         depthFormat
    );

    ~UIManager();

    UIManager(const UIManager&) = delete;
    UIManager& operator=(const UIManager&) = delete;

    void drawUI(UIState& state, float fps);
    void render(VkCommandBuffer commandBuffer);

    bool wantsMouse() const;
    bool wantsKeyboard() const;

    void destroy();
};