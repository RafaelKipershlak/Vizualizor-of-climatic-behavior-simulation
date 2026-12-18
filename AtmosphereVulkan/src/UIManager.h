#pragma once

#include <cstdint>
#include <string>
#include <vulkan/vulkan.h>
#include <array>

struct GLFWwindow;

enum class NavigationTool
{
    Pan,
    Orbit
};

struct ColorMappingRange
{
    float minValue;
    float maxValue;
};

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

    // Fixed default ranges for particle color mapping
    ColorMappingRange temperatureColorRange{ 0.0f, 5.0f };
    ColorMappingRange windSpeedColorRange{ 0.0f, 5.0f };
    ColorMappingRange humidityColorRange{ 0.0f, 1.0f };
    ColorMappingRange latentHeatColorRange{ 0.0f, 1.0f };

    // Panel 3: Viewport Navigation
    NavigationTool activeNavigationTool = NavigationTool::Orbit;
    bool requestZoomIn = false;
    bool requestZoomOut = false;

    // Panel 4: Information and Metadata
    bool showInfoPanel = true;

    // Simulation Metadata
    std::string datasetName = "No dataset loaded";
    float cameraAltitudeKm = 0.0f;
    float centerLatitude = 0.0f;
    float centerLongitude = 0.0f;

    // Performance and Statistics
    uint32_t activeParticles = 0;
    uint32_t visibleParticles = 0;
    float frameTimeMs = 0.0f;
    float computeLoadPercent = 0.0f;
    float gpuMemoryMB = 0.0f;

    // Scientific Analytics: on-demand generation
    bool requestTemperatureHistogram = false;
    bool requestWindHistogram = false;
    bool requestHumidityHistogram = false;
    bool requestTemperatureProfile = false;

    // Temperature Histogram Results
    bool hasTemperatureHistogram = false;
    bool temperatureHistogramIsStale = false;

    float temperatureMin = 0.0f;
    float temperatureMax = 0.0f;

    uint32_t temperatureValidCount = 0;

    std::array<uint32_t, 64> temperatureHistogramBins{};

    // Snapshot metadata
    double temperatureSnapshotTime = 0.0;
    uint32_t temperatureSnapshotFirstFrame = 0;
    uint32_t temperatureSnapshotSecondFrame = 0;
    float temperatureSnapshotAlpha = 0.0f;

    // wind Histogram Results
    bool hasWindHistogram = false;
    bool windHistogramIsStale = false;

    std::array<uint32_t, 64> windHistogramBins{};

    double windSnapshotTime = 0.0;
    uint32_t windSnapshotFirstFrame = 0;
    uint32_t windSnapshotSecondFrame = 0;
    float windSnapshotAlpha = 0.0f;

    // Humidity Histogram Results
    bool hasHumidityHistogram = false;
    bool humidityHistogramIsStale = false;

    float humidityMin = 0.0f;
    float humidityMax = 0.0f;

    uint32_t humidityValidCount = 0;

    std::array<uint32_t, 64> humidityHistogramBins{};

    // Snapshot metadata
    double humiditySnapshotTime = 0.0;
    uint32_t humiditySnapshotFirstFrame = 0;
    uint32_t humiditySnapshotSecondFrame = 0;
    float humiditySnapshotAlpha = 0.0f;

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
    void drawNavigationToolbar(UIState& state, float topY, float bottomH, float leftW, float rightW);
    void drawInfoPanel(UIState& state, float topY, float bottomH, float rightW);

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