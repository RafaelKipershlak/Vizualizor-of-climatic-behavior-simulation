#include "UIManager.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <cmath>
#include <iostream>

namespace
{
    bool isSrgbFormat(VkFormat format)
    {
        return format == VK_FORMAT_B8G8R8A8_SRGB
            || format == VK_FORMAT_R8G8B8A8_SRGB
            || format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
    }

    float toLinearChannel(int channel255, bool linearize)
    {
        float v = static_cast<float>(channel255) / 255.0f;
        return linearize ? std::pow(v, 2.2f) : v;
    }

    ImVec4 makeColor(int r, int g, int b, float a, bool linearize)
    {
        return ImVec4(
            toLinearChannel(r, linearize),
            toLinearChannel(g, linearize),
            toLinearChannel(b, linearize),
            a
        );
    }

    ImU32 makeU32(int r, int g, int b, int a, bool linearize)
    {
        return IM_COL32(
            static_cast<int>(toLinearChannel(r, linearize) * 255.0f),
            static_cast<int>(toLinearChannel(g, linearize) * 255.0f),
            static_cast<int>(toLinearChannel(b, linearize) * 255.0f),
            a
        );
    }
}

UIManager::UIManager(
    GLFWwindow*      window,
    VkInstance       instance,
    VkPhysicalDevice physicalDevice,
    VkDevice         device,
    uint32_t         graphicsFamily,
    VkQueue          graphicsQueue,
    uint32_t         swapchainImageCount,
    VkFormat         colorFormat,
    VkFormat         depthFormat)
    : device(device), useLinearColors(isSrgbFormat(colorFormat))
{
    VkDescriptorPoolSize poolSizes[] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16 }
    };

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets       = 16;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes    = poolSizes;

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create ImGui descriptor pool!");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // Stop Dear ImGui from reading/writing imgui.ini
    applyTheme();

    ImGui_ImplGlfw_InitForVulkan(window, true);

    VkFormat colorFormats[] = { colorFormat };

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.Instance       = instance;
    initInfo.PhysicalDevice = physicalDevice;
    initInfo.Device         = device;
    initInfo.QueueFamily    = graphicsFamily;
    initInfo.Queue          = graphicsQueue;
    initInfo.DescriptorPool = descriptorPool;
    initInfo.MinImageCount  = std::max(2u, swapchainImageCount);
    initInfo.ImageCount     = std::max(2u, swapchainImageCount);
    initInfo.MSAASamples    = VK_SAMPLE_COUNT_1_BIT;

    initInfo.UseDynamicRendering = true;
    initInfo.PipelineRenderingCreateInfo.sType                   = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    initInfo.PipelineRenderingCreateInfo.colorAttachmentCount    = 1;
    initInfo.PipelineRenderingCreateInfo.pColorAttachmentFormats = colorFormats;
    initInfo.PipelineRenderingCreateInfo.depthAttachmentFormat   = depthFormat;

    if (!ImGui_ImplVulkan_Init(&initInfo))
    {
        throw std::runtime_error("Failed to initialize ImGui Vulkan backend!");
    }

    initialized = true;
}

UIManager::~UIManager()
{
    destroy();
}

void UIManager::applyTheme()
{
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();

    s.WindowRounding   = 6.0f;
    s.ChildRounding    = 4.0f;
    s.FrameRounding    = 4.0f;
    s.GrabRounding     = 8.0f;
    s.PopupRounding    = 4.0f;
    s.WindowBorderSize = 1.0f;
    s.FrameBorderSize  = 1.0f;
    s.WindowPadding    = ImVec2(12.0f, 10.0f);
    s.ItemSpacing      = ImVec2(8.0f, 6.0f);
    s.FramePadding     = ImVec2(8.0f, 4.0f);

    const bool lin = useLinearColors;
    ImVec4* c = s.Colors;

    // Deep midnight-navy palette (distinct from the pitch-black 3D space viewport)
    c[ImGuiCol_WindowBg]             = makeColor(16,  24,  40,  0.96f, lin);
    c[ImGuiCol_PopupBg]              = makeColor(18,  27,  45,  0.98f, lin);
    c[ImGuiCol_MenuBarBg]            = makeColor(13,  20,  34,  1.00f, lin);
    c[ImGuiCol_Border]               = makeColor(42,  62,  96,  0.95f, lin);
    c[ImGuiCol_Separator]            = makeColor(42,  62,  96,  0.85f, lin);
    c[ImGuiCol_FrameBg]              = makeColor(24,  36,  58,  1.00f, lin);
    c[ImGuiCol_FrameBgHovered]       = makeColor(34,  52,  82,  1.00f, lin);
    c[ImGuiCol_FrameBgActive]        = makeColor(44,  68,  108, 1.00f, lin);
    c[ImGuiCol_Button]               = makeColor(24,  38,  62,  1.00f, lin);
    c[ImGuiCol_ButtonHovered]        = makeColor(38,  60,  96,  1.00f, lin);
    c[ImGuiCol_ButtonActive]         = makeColor(52,  120, 235, 1.00f, lin);
    c[ImGuiCol_CheckMark]            = makeColor(255, 255, 255, 1.00f, lin);
    c[ImGuiCol_SliderGrab]           = makeColor(56,  135, 250, 1.00f, lin);
    c[ImGuiCol_SliderGrabActive]     = makeColor(90,  165, 255, 1.00f, lin);
    c[ImGuiCol_Header]               = makeColor(28,  44,  72,  1.00f, lin);
    c[ImGuiCol_HeaderHovered]        = makeColor(42,  72,  120, 1.00f, lin);
    c[ImGuiCol_ScrollbarBg]          = makeColor(12,  18,  30,  0.90f, lin);
    c[ImGuiCol_ScrollbarGrab]        = makeColor(42,  62,  96,  1.00f, lin);
    c[ImGuiCol_ScrollbarGrabHovered] = makeColor(58,  86,  132, 1.00f, lin);
    c[ImGuiCol_ScrollbarGrabActive]  = makeColor(74,  112, 170, 1.00f, lin);
    c[ImGuiCol_Text]                 = makeColor(225, 232, 242, 1.00f, lin);
    c[ImGuiCol_TextDisabled]         = makeColor(138, 156, 184, 1.00f, lin);
}

void UIManager::destroy()
{
    if (initialized)
    {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        initialized = false;
    }

    if (descriptorPool != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(device, descriptorPool, nullptr);
        descriptorPool = VK_NULL_HANDLE;
    }
}

void UIManager::drawUI(UIState& state, float fps)
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();

    const float headerH = 34.0f;
    const float leftW = std::clamp(vp->Size.x * 0.22f, 300.0f, 340.0f);
    const float bottomH = state.showTimelinePanel ? 98.0f : 0.0f;
    const float rightW = std::clamp(vp->Size.x * 0.25f, 300.0f, 360.0f);

    drawHeaderBar(state, fps);

    if (state.showLayersPanel)
        drawLayersPanel(state, headerH, bottomH, leftW);

    drawNavigationToolbar(state, headerH, bottomH, leftW, rightW);

    if (state.showInfoPanel)
        drawInfoPanel(state, headerH, bottomH, rightW);

    if (state.showTimelinePanel)
        drawTimelinePanel(state, bottomH);
}

void UIManager::render(VkCommandBuffer commandBuffer)
{
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);
}

bool UIManager::wantsMouse() const
{
    return ImGui::GetIO().WantCaptureMouse;
}

bool UIManager::wantsKeyboard() const
{
    return ImGui::GetIO().WantCaptureKeyboard;
}

// =========================================================================
// Panel 0: Top Header Bar
// =========================================================================
void UIManager::drawHeaderBar(UIState& state, float fps)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 8.0f));
    if (ImGui::BeginMainMenuBar())
    {
        ImGui::TextColored(makeColor(115, 195, 255, 1.0f, useLinearColors), "4D Climate Visualizer");
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextDisabled("|");
        ImGui::SameLine(0.0f, 10.0f);

        if (ImGui::BeginMenu("File"))
        {
            ImGui::MenuItem("Load Dataset...", nullptr, false, false);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View"))
        {
            ImGui::MenuItem("Layers Panel",      nullptr, &state.showLayersPanel);
            ImGui::MenuItem("Timeline Controls", nullptr, &state.showTimelinePanel);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Layers"))
        {
            if (ImGui::MenuItem("Enable All"))  state.activeLayerMask = 0x1FFu;
            if (ImGui::MenuItem("Disable All")) state.activeLayerMask = 0x000u;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Playback"))
        {
            if (ImGui::MenuItem(state.isPlaying ? "Pause" : "Play")) state.isPlaying = !state.isPlaying;
            ImGui::MenuItem("Loop", nullptr, &state.loopPlayback);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tools"))
        {
            if (ImGui::MenuItem("Reset Camera View")) state.requestResetView = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help"))
        {
            ImGui::MenuItem("4D Climate Visualizer", nullptr, false, false);
            ImGui::EndMenu();
        }

        // Right-aligned live FPS readout
        char fpsText[32];
        snprintf(fpsText, sizeof(fpsText), "FPS: %.0f", fps);
        float textW = ImGui::CalcTextSize(fpsText).x;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - textW - 18.0f));
        ImGui::TextUnformatted(fpsText);

        ImGui::EndMainMenuBar();
    }
    ImGui::PopStyleVar();
}

// =========================================================================
// Panel 1: Left Layers & Display Settings
// =========================================================================
void UIManager::drawLayersPanel(UIState& state, float topY, float bottomH, float leftW)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float pad = 6.0f;
    const bool  lin = useLinearColors;

    ImGui::SetNextWindowPos(ImVec2(pad, topY + pad), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(leftW - pad, std::max(100.0f, vp->Size.y - topY - bottomH - pad * 2.0f)), ImGuiCond_Always);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove
                           | ImGuiWindowFlags_NoResize
                           | ImGuiWindowFlags_NoCollapse
                           | ImGuiWindowFlags_NoTitleBar;

    if (ImGui::Begin("LayersPanel", nullptr, flags))
    {
        ImGui::TextColored(makeColor(190, 220, 255, 1.0f, lin), "LAYERS");
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextDisabled("Atmospheric Phenomena");
        ImGui::Spacing();

        struct LayerDef { const char* name; int r, g, b; };
        static const LayerDef layers[9] = {
            { "Global Convective Cells",   55,  150, 255 },
            { "Streamlines (Wind)",        50,  215, 225 },
            { "Solar Heating",             255, 165, 35  },
            { "Polar Cooling",             90,  165, 255 },
            { "Latent Heat Fluxes",        155, 100, 255 },
            { "Water Vapor Concentration", 75,  145, 220 },
            { "Condensation Zones",        65,  200, 120 },
            { "Cloud Formation",           215, 225, 235 },
            { "Precipitation Events",      115, 185, 255 }
        };

        ImDrawList* dl = ImGui::GetWindowDrawList();
        float checkX   = ImGui::GetWindowContentRegionMax().x - 22.0f;

        for (int i = 0; i < 9; i++)
        {
            ImVec2 rowPos = ImGui::GetCursorScreenPos();
            dl->AddCircleFilled(
                ImVec2(rowPos.x + 5.0f, rowPos.y + 9.0f),
                4.0f,
                makeU32(layers[i].r, layers[i].g, layers[i].b, 255, lin)
            );

            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 16.0f);
            ImGui::TextUnformatted(layers[i].name);
            ImGui::SameLine(checkX);

            bool enabled = (state.activeLayerMask & (1u << i)) != 0;
            ImGui::PushID(i);
            ImGui::PushStyleColor(
                ImGuiCol_FrameBg,
                enabled ? makeColor(48, 125, 245, 1.0f, lin) : makeColor(20, 28, 42, 1.0f, lin)
            );
            if (ImGui::Checkbox("##chk", &enabled))
            {
                if (enabled) state.activeLayerMask |=  (1u << i);
                else         state.activeLayerMask &= ~(1u << i);
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextDisabled("Display Settings");
        ImGui::Spacing();

        float availW  = ImGui::GetContentRegionAvail().x;
        float labelW  = 108.0f;
        float valueW  = 46.0f;
        float sliderW = std::max(60.0f, availW - labelW - valueW - 12.0f);

        // Particle Size row
        ImGui::TextUnformatted("Particle Size");
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(sliderW);
        ImGui::SliderFloat("##PartSize", &state.particleSize, 1.0f, 10.0f, "");
        ImGui::SameLine();
        ImGui::Text("%.1f px", state.particleSize);

        // Opacity row
        ImGui::TextUnformatted("Opacity");
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(sliderW);
        ImGui::SliderFloat("##Opacity", &state.opacity, 0.05f, 1.0f, "");
        ImGui::SameLine();
        ImGui::Text("%.2f", state.opacity);

        ImGui::Spacing();
        ImGui::TextDisabled("Color Mapping");
        static const char* colorModes[] = {
            "Temperature (C)",
            "Wind Speed (m/s)",
            "Humidity (g/kg)",
            "Latent Heat"
        };
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##ColorMap", &state.colorMapMode, colorModes, 4);


        // --------------------------------------------------
        // Color Mapping Range
        // --------------------------------------------------

        ColorMappingRange* activeRange = nullptr;
        const char* colorUnit = "";

        switch (state.colorMapMode)
        {
        case 0:
            activeRange = &state.temperatureColorRange;
            colorUnit = "C";
            break;

        case 1:
            activeRange = &state.windSpeedColorRange;
            colorUnit = "m/s";
            break;

        case 2:
            activeRange = &state.humidityColorRange;
            colorUnit = "g/kg";
            break;

        case 3:
            activeRange = &state.latentHeatColorRange;
            colorUnit = "";
            break;

        default:
            activeRange = &state.temperatureColorRange;
            break;
        }

        ImGui::Spacing();

        ImVec2 barPos = ImGui::GetCursorScreenPos();
        float barW = ImGui::GetContentRegionAvail().x - 22.0f;
        float barH = 12.0f;

        ImU32 c0 = makeU32(25, 75, 230, 255, lin);
        ImU32 c1 = makeU32(30, 200, 230, 255, lin);
        ImU32 c2 = makeU32(240, 215, 70, 255, lin);
        ImU32 c3 = makeU32(235, 65, 30, 255, lin);

        float seg = barW / 3.0f;

        dl->AddRectFilledMultiColor(
            ImVec2(barPos.x, barPos.y),
            ImVec2(barPos.x + seg, barPos.y + barH),
            c0, c1, c1, c0
        );

        dl->AddRectFilledMultiColor(
            ImVec2(barPos.x + seg, barPos.y),
            ImVec2(barPos.x + seg * 2.0f, barPos.y + barH),
            c1, c2, c2, c1
        );

        dl->AddRectFilledMultiColor(
            ImVec2(barPos.x + seg * 2.0f, barPos.y),
            ImVec2(barPos.x + barW, barPos.y + barH),
            c2, c3, c3, c2
        );

        ImU32 lblCol = makeU32(150, 165, 190, 255, lin);

        dl->AddText(
            ImVec2(barPos.x + barW + 6.0f, barPos.y - 1.0f),
            lblCol,
            colorUnit
        );

        // Dynamic numerical labels
        char ticks[5][32];

        for (int t = 0; t < 5; t++)
        {
            float frac = static_cast<float>(t) / 4.0f;

            float value = activeRange->minValue +
                (activeRange->maxValue - activeRange->minValue) * frac;

            snprintf(ticks[t], sizeof(ticks[t]), "%.2f", value);

            float tw = ImGui::CalcTextSize(ticks[t]).x;
            float tx = barPos.x + frac * barW - frac * tw;

            dl->AddText(
                ImVec2(tx, barPos.y + barH + 3.0f),
                lblCol,
                ticks[t]
            );
        }

        ImGui::Dummy(ImVec2(barW + 22.0f, barH + 18.0f));

        // --------------------------------------------------
        // Editable Color Mapping Range
        // --------------------------------------------------

        ImGui::Spacing();
        ImGui::TextDisabled("Color Range");

        float previousMin = activeRange->minValue;
        float previousMax = activeRange->maxValue;

        bool rangeChanged = false;

        ImGui::SetNextItemWidth(100.0f);
        rangeChanged |= ImGui::InputFloat(
            "Min##ColorRange",
            &activeRange->minValue,
            0.1f,
            1.0f,
            "%.2f"
        );

        ImGui::SameLine();

        ImGui::SetNextItemWidth(100.0f);
        rangeChanged |= ImGui::InputFloat(
            "Max##ColorRange",
            &activeRange->maxValue,
            0.1f,
            1.0f,
            "%.2f"
        );

        // Reject invalid ranges and restore the previous values.
        if (rangeChanged)
        {
            bool validRange =
                std::isfinite(activeRange->minValue) &&
                std::isfinite(activeRange->maxValue) &&
                activeRange->minValue < activeRange->maxValue;

            if (!validRange)
            {
                activeRange->minValue = previousMin;
                activeRange->maxValue = previousMax;
            }
        }

        // Reset View button pinned near bottom
        float availY = ImGui::GetContentRegionAvail().y;
        if (availY > 38.0f) ImGui::Dummy(ImVec2(0.0f, availY - 36.0f));
        if (ImGui::Button("Reset View", ImVec2(-1.0f, 28.0f)))
        {
            state.requestResetView = true;
        }
    }
    ImGui::End();
}

// =========================================================================
// Panel 5: Bottom Spatio-Temporal Timeline & Playback Controls
// =========================================================================
/**
 * @brief Draws the timeline, playback controls, and simulation timing settings.
 *
 * @param state    UI state containing playback and timeline settings.
 * @param bottomH  Height reserved for the bottom timeline panel.
 */
void UIManager::drawTimelinePanel(UIState& state, float bottomH)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float pad = 6.0f;
    const bool  lin = useLinearColors;
    float panelW = vp->Size.x - pad * 2.0f;

    ImGui::SetNextWindowPos(ImVec2(pad, vp->Size.y - bottomH), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(panelW, bottomH - pad), ImGuiCond_Always);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove
                           | ImGuiWindowFlags_NoResize
                           | ImGuiWindowFlags_NoCollapse
                           | ImGuiWindowFlags_NoTitleBar;

    if (ImGui::Begin("TimelinePanel", nullptr, flags))
    {
        ImGui::TextColored(makeColor(95, 220, 155, 1.0f, lin), "TIMELINE & PLAYBACK CONTROLS");
        float tsW = ImGui::CalcTextSize(state.simTimestamp.c_str()).x;
        ImGui::SameLine(std::max(230.0f, (panelW - tsW) * 0.5f));
        ImGui::TextUnformatted(state.simTimestamp.c_str());

        ImGui::Spacing();

        const int maxFrame = std::max(0, state.totalFrames - 1);
        int   displayFrame = state.currentFrame;
        float displayAlpha = state.alpha;
        if (displayAlpha >= 0.999f && displayFrame < maxFrame)
        {
            displayFrame += 1;
            displayAlpha  = 0.0f;
        }

        // Transport buttons
        ImVec2 btnSz(32.0f, 26.0f);
        if (ImGui::Button(state.isPlaying ? "||" : ">", btnSz))
        {
            state.isPlaying = !state.isPlaying;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(state.isPlaying ? "Pause" : "Play");

        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button("[]", btnSz))
        {
            state.isPlaying       = false;
            state.seekTargetFrame = 0;
            state.requestSeek     = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop (Frame 0)");

        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button("|<", btnSz))
        {
            state.seekTargetFrame = std::max(0, displayFrame - 1);
            state.requestSeek     = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Previous Frame");

        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button("<", btnSz))
        {
            state.seekTargetFrame = displayFrame;
            state.requestSeek     = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Restart Current Frame");

        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button(">|", btnSz))
        {
            state.seekTargetFrame = std::min(maxFrame, displayFrame + 1);
            state.requestSeek     = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Next Frame");

        // Responsive scrub track
        ImGui::SameLine(0.0f, 16.0f);
        float rightControlsW = 300.0f;
        float trackW = std::max(120.0f, ImGui::GetContentRegionAvail().x - rightControlsW);
        ImVec2 trackPos = ImGui::GetCursorScreenPos();
        float trackMidY = trackPos.y + 13.0f;

        ImGui::InvisibleButton("##TimelineTrack", ImVec2(trackW, 30.0f));
        const bool isHovering = ImGui::IsItemHovered();
        const bool isDragging = ImGui::IsItemActive();
        const bool wasDeactivated = ImGui::IsItemDeactivated();

        int hoverFrame = displayFrame;
        if (isHovering || isDragging || wasDeactivated)
        {
            float rel = std::clamp((ImGui::GetIO().MousePos.x - trackPos.x) / trackW, 0.0f, 1.0f);
            hoverFrame = static_cast<int>(std::round(rel * static_cast<float>(maxFrame)));
            if (isHovering || isDragging)
            {
                ImGui::SetTooltip("Frame %d", hoverFrame);
            }
        }

        // Trigger the GPU seek once on mouse release so dragging stays smooth
        if (wasDeactivated)
        {
            state.seekTargetFrame = hoverFrame;
            state.requestSeek     = true;
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddLine(ImVec2(trackPos.x, trackMidY), ImVec2(trackPos.x + trackW, trackMidY), makeU32(65, 82, 110, 255, lin), 2.0f);

        // Draw one tick mark per actual simulation frame
        const int tickCount = std::max(1, maxFrame);
        const int tickStep  = std::max(1, tickCount / 50);
        for (int i = 0; i <= tickCount; i += tickStep)
        {
            float tx = trackPos.x + (static_cast<float>(i) / static_cast<float>(tickCount)) * trackW;
            bool major = (state.totalFrames <= 20) || (i % 5 == 0) || (i == tickCount);
            float h  = major ? 7.0f : 4.0f;
            dl->AddLine(ImVec2(tx, trackMidY - h), ImVec2(tx, trackMidY + h), makeU32(85, 105, 135, 220, lin), 1.0f);
        }

        // Subtle hover snap marker
        if (isHovering && !isDragging && maxFrame > 0)
        {
            float hx = trackPos.x + (static_cast<float>(hoverFrame) / static_cast<float>(maxFrame)) * trackW;
            dl->AddRectFilled(ImVec2(hx - 2.0f, trackMidY - 8.0f), ImVec2(hx + 2.0f, trackMidY + 8.0f), makeU32(150, 195, 255, 140, lin), 2.0f);
        }
        

       // Playhead knob (stays on target frame while dragging AND on the release/button-click frame)
        const bool useSeekPreview = isDragging || state.requestSeek;
        const int  previewFrame   = isDragging ? hoverFrame : state.seekTargetFrame;

        float progress = (maxFrame > 0)
            ? (useSeekPreview
                ? static_cast<float>(previewFrame) / static_cast<float>(maxFrame)
                : (static_cast<float>(displayFrame) + displayAlpha) / static_cast<float>(maxFrame))
            : 0.0f;
        float knobX = trackPos.x + std::clamp(progress, 0.0f, 1.0f) * trackW;
        ImU32 accentCol = makeU32(56, 145, 255, 255, lin);
        dl->AddLine(ImVec2(trackPos.x, trackMidY), ImVec2(knobX, trackMidY), accentCol, 2.5f);
        dl->AddRectFilled(ImVec2(knobX - 4.0f, trackMidY - 9.0f), ImVec2(knobX + 4.0f, trackMidY + 9.0f), accentCol, 3.0f);

        char startLbl[24], midLbl[32], endLbl[24];
        snprintf(startLbl, sizeof(startLbl), "Frame 0");
        snprintf(midLbl,   sizeof(midLbl),   "Frame %d (a=%.2f)", useSeekPreview ? previewFrame : displayFrame, useSeekPreview ? 0.0f : displayAlpha);
        snprintf(endLbl,   sizeof(endLbl),   "Frame %d", maxFrame);

        ImU32 tickTextCol = makeU32(140, 155, 180, 255, lin);
        float midW = ImGui::CalcTextSize(midLbl).x;
        float endW = ImGui::CalcTextSize(endLbl).x;
        dl->AddText(ImVec2(trackPos.x, trackMidY + 11.0f), tickTextCol, startLbl);
        dl->AddText(ImVec2(trackPos.x + (trackW - midW) * 0.5f, trackMidY + 11.0f), accentCol, midLbl);
        dl->AddText(ImVec2(trackPos.x + trackW - endW, trackMidY + 11.0f), tickTextCol, endLbl);

        // Speed selector + Loop toggle
        ImGui::SameLine(0.0f, 14.0f);
        static const char* speedLabels[] = { "0.25x", "0.5x", "1x", "2x", "4x" };
        static const float speedValues[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
        int speedIdx = 2;
        for (int i = 0; i < 5; i++)
            if (std::abs(state.playbackSpeed - speedValues[i]) < 0.05f) speedIdx = i;

        ImGui::SetNextItemWidth(62.0f);
        if (ImGui::Combo("##Speed", &speedIdx, speedLabels, 5))
        {
            state.playbackSpeed = speedValues[speedIdx];
        }

        ImGui::SameLine(0.0f, 6.0f);
        const bool wasLooping = state.loopPlayback;
        if (wasLooping) 
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.90f, 1.0f));
        
        if (ImGui::Button("Loop", ImVec2(56.0f, 26.0f)))
            state.loopPlayback = !state.loopPlayback;
        if (wasLooping)
            ImGui::PopStyleColor();
        
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextUnformatted("s/frame");

        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetNextItemWidth(90.0f);

        ImGui::InputFloat(
            "##SecondsPerFrame",
            &state.secondsPerFrame,
            0.1f,
            1.0f,
            "%.1f"
        );

        // Keep the value within the supported range.
        state.secondsPerFrame = std::clamp(
            state.secondsPerFrame,
            0.1f,
            120.0f
        );
    }
    ImGui::End();
}

// =========================================================================
// Panel 3: Viewport Navigation Toolbar
// =========================================================================
void UIManager::drawNavigationToolbar(
    UIState& state,
    float topY,
    float bottomH,
    float leftW,
    float rightW)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();

    constexpr float pad = 8.0f;
    constexpr float toolbarW = 58.0f;
    constexpr float buttonSize = 40.0f;
    constexpr float compassClearance = 80.0f;

    const float toolbarX = vp->Pos.x + vp->Size.x - rightW - toolbarW;
    const float toolbarY = vp->Pos.y + topY + pad;

    const float availableHeight =
        vp->Size.y - topY - bottomH - compassClearance - pad * 2.0f;

    const float toolbarH = std::max(120.0f, availableHeight);

    ImGui::SetNextWindowPos(
        ImVec2(toolbarX, toolbarY),
        ImGuiCond_Always
    );

    ImGui::SetNextWindowSize(
        ImVec2(toolbarW, toolbarH),
        ImGuiCond_Always
    );

    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("NavigationToolbar", nullptr, flags))
    {
        const bool lin = useLinearColors;

        ImGui::SetCursorPosX(
            (ImGui::GetWindowWidth() - ImGui::CalcTextSize("VIEW").x) * 0.5f
        );

        ImGui::TextDisabled("VIEW");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const float buttonX =
            (ImGui::GetWindowWidth() - buttonSize) * 0.5f;

        ImGui::SetCursorPosX(buttonX);

        const bool orbitActive =
            state.activeNavigationTool == NavigationTool::Orbit;

        if (orbitActive)
        {
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                makeColor(45, 115, 220, 1.0f, lin)
            );
        }

        if (ImGui::Button("O", ImVec2(buttonSize, buttonSize)))
        {
            state.activeNavigationTool = NavigationTool::Orbit;
        }

        if (orbitActive)
            ImGui::PopStyleColor();

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Orbit / Rotate");

        ImGui::SetCursorPosX(buttonX);

        const bool panActive =
            state.activeNavigationTool == NavigationTool::Pan;

        if (panActive)
        {
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                makeColor(45, 115, 220, 1.0f, lin)
            );
        }

        if (ImGui::Button("P", ImVec2(buttonSize, buttonSize)))
        {
            state.activeNavigationTool = NavigationTool::Pan;
        }

        if (panActive)
            ImGui::PopStyleColor();

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Pan");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::SetCursorPosX(buttonX);

        if (ImGui::Button("+", ImVec2(buttonSize, buttonSize)))
        {
            state.requestZoomIn = true;
        }

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Zoom In");

        ImGui::SetCursorPosX(buttonX);

        if (ImGui::Button("-", ImVec2(buttonSize, buttonSize)))
        {
            state.requestZoomOut = true;
        }

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Zoom Out");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::SetCursorPosX(buttonX);

        if (ImGui::Button("R", ImVec2(buttonSize, buttonSize)))
        {
            state.requestResetView = true;
        }

        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Reset / Fit View");
    }

    ImGui::End();
}

void UIManager::drawInfoPanel(
    UIState& state,
    float topY,
    float bottomH,
    float rightW)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();

    const float panelX = vp->Pos.x + vp->Size.x - rightW;
    const float panelY = vp->Pos.y + topY;
    const float panelH = vp->Size.y - topY - bottomH;

    ImGui::SetNextWindowPos(ImVec2(panelX, panelY), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(rightW, panelH), ImGuiCond_Always);

    ImGui::Begin(
        "Information",
        nullptr,
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove
    );

    auto drawStatRow = [](const char* label, const char* value)
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", label);
            ImGui::SameLine(170.0f);
            ImGui::TextUnformatted(value);
        };

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("SIMULATION METADATA");
    ImGui::Spacing();

    drawStatRow("Dataset", state.datasetName.c_str());
    drawStatRow("Simulation Time", state.simTimestamp.c_str());

    char valueBuffer[64];

    snprintf(valueBuffer, sizeof(valueBuffer), "%.2f km",
        state.cameraAltitudeKm);
    drawStatRow("Camera Altitude", valueBuffer);

    snprintf(valueBuffer, sizeof(valueBuffer), "%.4f",
        state.centerLatitude);
    drawStatRow("Center Latitude", valueBuffer);

    snprintf(valueBuffer, sizeof(valueBuffer), "%.4f",
        state.centerLongitude);
    drawStatRow("Center Longitude", valueBuffer);


    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("PERFORMANCE & STATISTICS");
    ImGui::Spacing();

    // Active particles
    snprintf(valueBuffer, sizeof(valueBuffer), "%u",
        state.activeParticles);
    drawStatRow("Active Particles", valueBuffer);

    // Visible particles
    snprintf(valueBuffer, sizeof(valueBuffer), "%u",
        state.visibleParticles);
    drawStatRow("Visible Particles", valueBuffer);

    // Frame time
    snprintf(valueBuffer, sizeof(valueBuffer), "%.2f ms",
        state.frameTimeMs);
    drawStatRow("Frame Time", valueBuffer);

    ImGui::Spacing();

    // Compute Load
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Compute Load");
    ImGui::SameLine(170.0f);

    ImGui::PushItemWidth(-1.0f);
    ImGui::ProgressBar(
        std::clamp(state.computeLoadPercent / 100.0f, 0.0f, 1.0f),
        ImVec2(-1.0f, 16.0f),
        nullptr
    );
    ImGui::PopItemWidth();

    ImGui::Spacing();

    // GPU Memory
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("GPU Memory (VRAM)");
    ImGui::SameLine(170.0f);

    snprintf(valueBuffer, sizeof(valueBuffer), "%.1f MB / 8192 MB",
        state.gpuMemoryMB);

    ImGui::ProgressBar(
        std::clamp(state.gpuMemoryMB / 8192.0f, 0.0f, 1.0f),
        ImVec2(-1.0f, 16.0f),
        valueBuffer
    );

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("SCIENTIFIC ANALYTICS");
    ImGui::Spacing();

    const float availablePanelWidth = ImGui::GetContentRegionAvail().x;
    const float chartWidth = (availablePanelWidth - 12.0f) / 2.0f;
    const float temperatureChartWidth = availablePanelWidth;

    const ImVec2 chartSize(chartWidth, 210.0f);
    const ImVec2 windChartSize(availablePanelWidth, 210.0f);

    // Temperature Distribution
    ImGui::BeginChild(
        "TemperatureChart",
        ImVec2(temperatureChartWidth, 210.0f),
        true
    );

    ImGui::Text("Temperature");
    ImGui::TextDisabled("Distribution");
    ImGui::Separator();

    ImGui::BeginDisabled(state.isPlaying);

    if (ImGui::Button("Generate##Temperature"))
        state.requestTemperatureHistogram = true;

    ImGui::EndDisabled();

    if (state.isPlaying)
        ImGui::TextDisabled("Pause simulation to generate");

    if (state.hasTemperatureHistogram)
    {
        ImGui::Spacing();

        if (state.temperatureHistogramIsStale)
            ImGui::TextColored(
                ImVec4(1.0f, 0.65f, 0.2f, 1.0f),
                "Snapshot outdated");
        else
            ImGui::TextColored(
                ImVec4(0.3f, 0.85f, 0.4f, 1.0f),
                "Current snapshot");

        ImGui::Text(
            "Range: %.3f - %.3f",
            state.temperatureMin,
            state.temperatureMax);

        ImGui::Text(
            "Valid particles: %u",
            state.temperatureValidCount);

        // Reserve space for the histogram.
        const float chartHeight = 65.0f;
        const ImVec2 chartOrigin = ImGui::GetCursorScreenPos();
        const float availableWidth = ImGui::GetContentRegionAvail().x;

        ImGui::InvisibleButton("TemperatureHistogramArea", ImVec2(availableWidth, chartHeight));

        const bool histogramHovered = ImGui::IsItemHovered();

        ImDrawList* drawList = ImGui::GetWindowDrawList();

        const float maxBarHeight = chartHeight - 4.0f;
        const float barWidth = availableWidth / 64.0f;

        uint32_t maxBinCount = 0;

        for (uint32_t count : state.temperatureHistogramBins)
            maxBinCount = std::max(maxBinCount, count);

        // Five temperature scale labels.
        const float minTemp = state.temperatureMin;
        const float maxTemp = state.temperatureMax;
        const float range = maxTemp - minTemp;

        if (maxBinCount > 0)
        {
            for (uint32_t i = 0; i < 64; ++i)
            {
                const float normalizedHeight =
                    static_cast<float>(state.temperatureHistogramBins[i]) /
                    static_cast<float>(maxBinCount);

                const float barHeight = normalizedHeight * maxBarHeight;

                const ImVec2 barMin(
                    chartOrigin.x + i * barWidth,
                    chartOrigin.y + chartHeight - barHeight);

                const ImVec2 barMax(
                    chartOrigin.x + (i + 1) * barWidth - 1.0f,
                    chartOrigin.y + chartHeight);

                // Same temperature gradient used by the Color Mapping legend.
                const ImU32 temperatureColors[4] = {
                    makeU32(25,  75,  230, 255, useLinearColors),
                    makeU32(30,  200, 230, 255, useLinearColors),
                    makeU32(240, 215, 70,  255, useLinearColors),
                    makeU32(235, 65,  30,  255, useLinearColors)
                };

                // Map each histogram bin to a position in the four-color gradient.
                const float colorPosition =
                    (static_cast<float>(i) / 63.0f) * 3.0f;

                const int colorSegment = std::min(
                    static_cast<int>(colorPosition),
                    2);

                const float colorAlpha = colorPosition - colorSegment;

                const ImVec4 colorA =
                    ImGui::ColorConvertU32ToFloat4(temperatureColors[colorSegment]);

                const ImVec4 colorB =
                    ImGui::ColorConvertU32ToFloat4(temperatureColors[colorSegment + 1]);

                const ImVec4 interpolatedColor(
                    colorA.x + (colorB.x - colorA.x) * colorAlpha,
                    colorA.y + (colorB.y - colorA.y) * colorAlpha,
                    colorA.z + (colorB.z - colorA.z) * colorAlpha,
                    1.0f
                );

                const ImU32 barColor =
                    ImGui::ColorConvertFloat4ToU32(interpolatedColor);

                const bool barHovered =
                    histogramHovered &&
                    ImGui::IsMouseHoveringRect(barMin, barMax);

                drawList->AddRectFilled(
                    barMin,
                    barMax,
                    barColor
                );

                if (barHovered)
                {
                    drawList->AddRect(
                        barMin,
                        barMax,
                        IM_COL32(255, 255, 255, 255),
                        0.0f,
                        0,
                        2.0f
                    );
                }

                if (histogramHovered &&
                    ImGui::IsMouseHoveringRect(barMin, barMax))
                {
                    const float binWidth =
                        (maxTemp - minTemp) / 64.0f;

                    const float binMin =
                        minTemp + static_cast<float>(i) * binWidth;

                    const float binMax = binMin + binWidth;

                    ImGui::BeginTooltip();

                    ImGui::Text("Bin: %u / 63", i);
                    ImGui::Text("Temperature: %.3f - %.3f", binMin, binMax);
                    ImGui::Text(
                        "Particles: %u",
                        state.temperatureHistogramBins[i]
                    );

                    ImGui::EndTooltip();
                }
            }
        }

        if (std::isfinite(minTemp) && std::isfinite(maxTemp) && range > 0.0f)
        {
            const bool containsZero = minTemp < 0.0f && maxTemp > 0.0f;

            float tickValues[5];
            float tickPositions[5];

            tickValues[0] = minTemp;
            tickValues[1] = minTemp + range * 0.25f;
            tickValues[3] = minTemp + range * 0.75f;
            tickValues[4] = maxTemp;

            tickPositions[0] = 0.0f;
            tickPositions[1] = 0.25f;
            tickPositions[3] = 0.75f;
            tickPositions[4] = 1.0f;

            if (containsZero)
            {
                tickValues[2] = 0.0f;
                tickPositions[2] = (0.0f - minTemp) / range;
            }
            else
            {
                tickValues[2] = minTemp + range * 0.5f;
                tickPositions[2] = 0.5f;
            }

            for (int i = 0; i < 5; ++i)
            {
                char label[32];
                snprintf(label, sizeof(label), "%.2f", tickValues[i]);

                const float textWidth = ImGui::CalcTextSize(label).x;

                float x = chartOrigin.x +
                    tickPositions[i] * availableWidth - textWidth * 0.5f;

                x = std::clamp(
                    x,
                    chartOrigin.x,
                    chartOrigin.x + availableWidth - textWidth
                );

                drawList->AddText(
                    ImVec2(x, chartOrigin.y + chartHeight + 2.0f),
                    IM_COL32(150, 165, 190, 255),
                    label
                );
            }

            ImGui::Dummy(ImVec2(availableWidth, 18.0f));
        }
        else
        {
            // All particles have the same temperature.
            ImGui::TextDisabled("Constant temperature: %.2f", minTemp);
        }
    }
    else
    {
        ImGui::Spacing();
        ImGui::TextDisabled("No histogram generated");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::TextDisabled(
        "Snapshot time: %.4f",
        state.temperatureSnapshotTime
    );

    ImGui::TextDisabled(
        "Frames: %u -> %u",
        state.temperatureSnapshotFirstFrame,
        state.temperatureSnapshotSecondFrame
    );

    ImGui::TextDisabled(
        "Interpolation: %.3f",
        state.temperatureSnapshotAlpha
    );

    ImGui::EndChild();

    // Wind Speed Distribution
    ImGui::BeginChild("WindChart", windChartSize, true);

    ImGui::Text("Wind Speed");
    ImGui::TextDisabled("Distribution");
    ImGui::Separator();

    // Generate button is available only while paused.
    ImGui::BeginDisabled(state.isPlaying);

    if (ImGui::Button("Generate##Wind"))
        state.requestWindHistogram = true;

    ImGui::EndDisabled();

    if (state.isPlaying)
        ImGui::TextDisabled("Pause simulation to generate");

    if (state.hasWindHistogram)
    {
        ImGui::Spacing();

        if (state.windHistogramIsStale)
        {
            ImGui::TextColored(
                ImVec4(1.0f, 0.65f, 0.2f, 1.0f),
                "Snapshot outdated"
            );
        }
        else
        {
            ImGui::TextColored(
                ImVec4(0.3f, 0.85f, 0.4f, 1.0f),
                "Current snapshot"
            );
        }

        ImGui::Text(
            "Range: %.3f - %.3f",
            state.windSpeedColorRange.minValue,
            state.windSpeedColorRange.maxValue
        );

        // Reserve space for the histogram.
        const float chartHeight = 65.0f;
        const ImVec2 chartOrigin = ImGui::GetCursorScreenPos();
        const float availableWidth = ImGui::GetContentRegionAvail().x;

        ImGui::InvisibleButton(
            "WindHistogramArea",
            ImVec2(availableWidth, chartHeight)
        );

        const bool histogramHovered = ImGui::IsItemHovered();

        ImDrawList* drawList = ImGui::GetWindowDrawList();

        const float maxBarHeight = chartHeight - 3.0f;
        const float barWidth = availableWidth / 64.0f;

        uint32_t maxBinCount = 0;

        for (uint32_t count : state.windHistogramBins)
            maxBinCount = std::max(maxBinCount, count);

        const float minSpeed = state.windSpeedColorRange.minValue;
        const float maxSpeed = state.windSpeedColorRange.maxValue;
        const float speedRange = maxSpeed - minSpeed;

        if (maxBinCount > 0)
        {
            for (uint32_t i = 0; i < 64; ++i)
            {
                const float normalizedHeight =
                    static_cast<float>(state.windHistogramBins[i]) /
                    static_cast<float>(maxBinCount);

                const float barHeight =
                    normalizedHeight * maxBarHeight;

                const ImVec2 barMin(
                    chartOrigin.x + i * barWidth,
                    chartOrigin.y + chartHeight - barHeight
                );

                const ImVec2 barMax(
                    chartOrigin.x + (i + 1) * barWidth - 1.0f,
                    chartOrigin.y + chartHeight
                );

                const ImU32 windColors[4] = {
    makeU32(25,  75,  230, 255, useLinearColors),
    makeU32(30,  200, 230, 255, useLinearColors),
    makeU32(240, 215, 70,  255, useLinearColors),
    makeU32(235, 65,  30,  255, useLinearColors)
                };

                const float colorPosition =
                    (static_cast<float>(i) / 63.0f) * 3.0f;

                const int colorSegment = std::min(
                    static_cast<int>(colorPosition),
                    2
                );

                const float colorAlpha =
                    colorPosition - colorSegment;

                const ImVec4 colorA =
                    ImGui::ColorConvertU32ToFloat4(
                        windColors[colorSegment]
                    );

                const ImVec4 colorB =
                    ImGui::ColorConvertU32ToFloat4(
                        windColors[colorSegment + 1]
                    );

                const ImVec4 interpolatedColor(
                    colorA.x + (colorB.x - colorA.x) * colorAlpha,
                    colorA.y + (colorB.y - colorA.y) * colorAlpha,
                    colorA.z + (colorB.z - colorA.z) * colorAlpha,
                    1.0f
                );

                const ImU32 color =
                    ImGui::ColorConvertFloat4ToU32(interpolatedColor);

                const bool barHovered =
                    histogramHovered &&
                    ImGui::IsMouseHoveringRect(barMin, barMax);

                drawList->AddRectFilled(
                    barMin,
                    barMax,
                    color
                );

                if (barHovered)
                {
                    drawList->AddRect(
                        barMin,
                        barMax,
                        IM_COL32(255, 255, 255, 255),
                        0.0f,
                        0,
                        2.0f
                    );

                    ImGui::BeginTooltip();

                    ImGui::Text("Bin: %u / 63", i);

                    if (speedRange > 0.0f)
                    {
                        const float binWidth = speedRange / 64.0f;

                        const float binMin =
                            minSpeed + static_cast<float>(i) * binWidth;

                        const float binMax = binMin + binWidth;

                        ImGui::Text(
                            "Wind speed: %.3f - %.3f",
                            binMin,
                            binMax
                        );
                    }
                    else
                    {
                        ImGui::Text(
                            "Wind speed: %.3f (constant)",
                            minSpeed
                        );
                    }

                    ImGui::Text(
                        "Particles: %u",
                        state.windHistogramBins[i]
                    );

                    ImGui::EndTooltip();
                }
            }
        }

        // Minimum and maximum scale labels.
        char minLabel[32];
        char maxLabel[32];

        snprintf(minLabel, sizeof(minLabel), "%.2f", minSpeed);
        snprintf(maxLabel, sizeof(maxLabel), "%.2f", maxSpeed);

        const ImU32 labelColor =
            IM_COL32(150, 165, 190, 255);

        drawList->AddText(
            ImVec2(chartOrigin.x, chartOrigin.y + chartHeight + 2.0f),
            labelColor,
            minLabel
        );

        const float maxLabelWidth =
            ImGui::CalcTextSize(maxLabel).x;

        drawList->AddText(
            ImVec2(
                chartOrigin.x + availableWidth - maxLabelWidth,
                chartOrigin.y + chartHeight + 2.0f
            ),
            labelColor,
            maxLabel
        );

        ImGui::Dummy(ImVec2(availableWidth, 17.0f));
    }
    else
    {
        ImGui::Spacing();
        ImGui::TextDisabled("No histogram generated");
    }

    ImGui::Spacing();
    ImGui::Separator();

    ImGui::TextDisabled(
        "Snapshot time: %.4f",
        state.windSnapshotTime
    );

    ImGui::TextDisabled(
        "Frames: %u -> %u",
        state.windSnapshotFirstFrame,
        state.windSnapshotSecondFrame
    );

    ImGui::TextDisabled(
        "Interpolation: %.3f",
        state.windSnapshotAlpha
    );

    ImGui::EndChild();


    // Humidity Distribution
    ImGui::BeginChild("HumidityChart", windChartSize, true);

    ImGui::Text("Humidity");
    ImGui::TextDisabled("Distribution");
    ImGui::Separator();

    // Generate button is available only while paused.
    ImGui::BeginDisabled(state.isPlaying);

    if (ImGui::Button("Generate##Humidity"))
        state.requestHumidityHistogram = true;

    ImGui::EndDisabled();

    if (state.isPlaying)
        ImGui::TextDisabled("Pause simulation to generate");

    if (state.hasHumidityHistogram)
    {
        ImGui::Spacing();

        if (state.humidityHistogramIsStale)
        {
            ImGui::TextColored(
                ImVec4(1.0f, 0.65f, 0.2f, 1.0f),
                "Snapshot outdated"
            );
        }
        else
        {
            ImGui::TextColored(
                ImVec4(0.3f, 0.85f, 0.4f, 1.0f),
                "Current snapshot"
            );
        }

        ImGui::Text(
            "Range: %.4f - %.4f",
            state.humidityColorRange.minValue,
            state.humidityColorRange.maxValue
        );

        ImGui::Text(
            "Valid particles: %u",
            state.humidityValidCount
        );

        // Reserve space for the histogram.
        const float chartHeight = 65.0f;
        const ImVec2 chartOrigin = ImGui::GetCursorScreenPos();
        const float availableWidth = ImGui::GetContentRegionAvail().x;

        ImGui::InvisibleButton(
            "HumidityHistogramArea",
            ImVec2(availableWidth, chartHeight)
        );

        const bool histogramHovered = ImGui::IsItemHovered();

        ImDrawList* drawList = ImGui::GetWindowDrawList();

        const float maxBarHeight = chartHeight - 3.0f;
        const float barWidth = availableWidth / 64.0f;

        uint32_t maxBinCount = 0;

        for (uint32_t count : state.humidityHistogramBins)
            maxBinCount = std::max(maxBinCount, count);

        const float minHumidity = state.humidityColorRange.minValue;
        const float maxHumidity = state.humidityColorRange.maxValue;
        const float humidityRange = maxHumidity - minHumidity;

        if (maxBinCount > 0)
        {
            for (uint32_t i = 0; i < 64; ++i)
            {
                const float normalizedHeight =
                    static_cast<float>(state.humidityHistogramBins[i]) /
                    static_cast<float>(maxBinCount);

                const float barHeight =
                    normalizedHeight * maxBarHeight;

                const ImVec2 barMin(
                    chartOrigin.x + i * barWidth,
                    chartOrigin.y + chartHeight - barHeight
                );

                const ImVec2 barMax(
                    chartOrigin.x + (i + 1) * barWidth - 1.0f,
                    chartOrigin.y + chartHeight
                );

                // Humidity gradient: dark blue to cyan.
                // Same four-color gradient used by particle.frag.
                const ImU32 humidityColors[4] = {
                    makeU32(26,  77,  255, 255, useLinearColors),
                    makeU32(0,   230, 230, 255, useLinearColors),
                    makeU32(255, 230, 26,  255, useLinearColors),
                    makeU32(255, 51,  26,  255, useLinearColors)
                };

                const float t = static_cast<float>(i) / 63.0f;

                int colorSegment = 0;
                float colorAlpha = 0.0f;

                if (t < 0.33f)
                {
                    colorSegment = 0;
                    colorAlpha = t / 0.33f;
                }
                else if (t < 0.66f)
                {
                    colorSegment = 1;
                    colorAlpha = (t - 0.33f) / 0.33f;
                }
                else
                {
                    colorSegment = 2;
                    colorAlpha = (t - 0.66f) / 0.34f;
                }

                const ImVec4 colorA =
                    ImGui::ColorConvertU32ToFloat4(
                        humidityColors[colorSegment]
                    );

                const ImVec4 colorB =
                    ImGui::ColorConvertU32ToFloat4(
                        humidityColors[colorSegment + 1]
                    );

                const ImVec4 interpolatedColor(
                    colorA.x + (colorB.x - colorA.x) * colorAlpha,
                    colorA.y + (colorB.y - colorA.y) * colorAlpha,
                    colorA.z + (colorB.z - colorA.z) * colorAlpha,
                    1.0f
                );

                const ImU32 color =
                    ImGui::ColorConvertFloat4ToU32(interpolatedColor);

                const bool barHovered =
                    histogramHovered &&
                    ImGui::IsMouseHoveringRect(barMin, barMax);

                drawList->AddRectFilled(
                    barMin,
                    barMax,
                    color
                );

                if (barHovered)
                {
                    drawList->AddRect(
                        barMin,
                        barMax,
                        IM_COL32(255, 255, 255, 255),
                        0.0f,
                        0,
                        2.0f
                    );

                    const float binWidth =
                        humidityRange / 64.0f;

                    const float binMin =
                        minHumidity + static_cast<float>(i) * binWidth;

                    const float binMax = binMin + binWidth;

                    ImGui::BeginTooltip();

                    ImGui::Text("Bin: %u / 63", i);

                    ImGui::Text(
                        "Humidity: %.5f - %.5f",
                        binMin,
                        binMax
                    );

                    ImGui::Text(
                        "Particles: %u",
                        state.humidityHistogramBins[i]
                    );

                    ImGui::EndTooltip();
                }
            }
        }

        // Minimum and maximum scale labels.
        char minLabel[32];
        char maxLabel[32];

        snprintf(minLabel, sizeof(minLabel), "%.3f", minHumidity);
        snprintf(maxLabel, sizeof(maxLabel), "%.3f", maxHumidity);

        const ImU32 labelColor =
            IM_COL32(150, 165, 190, 255);

        drawList->AddText(
            ImVec2(chartOrigin.x, chartOrigin.y + chartHeight + 2.0f),
            labelColor,
            minLabel
        );

        const float maxLabelWidth =
            ImGui::CalcTextSize(maxLabel).x;

        drawList->AddText(
            ImVec2(
                chartOrigin.x + availableWidth - maxLabelWidth,
                chartOrigin.y + chartHeight + 2.0f
            ),
            labelColor,
            maxLabel
        );

        ImGui::Dummy(ImVec2(availableWidth, 17.0f));
    }
    else
    {
        ImGui::Spacing();
        ImGui::TextDisabled("No histogram generated");
    }

    ImGui::Spacing();
    ImGui::Separator();

    ImGui::TextDisabled(
        "Snapshot time: %.4f",
        state.humiditySnapshotTime
    );

    ImGui::TextDisabled(
        "Frames: %u -> %u",
        state.humiditySnapshotFirstFrame,
        state.humiditySnapshotSecondFrame
    );

    ImGui::TextDisabled(
        "Interpolation: %.3f",
        state.humiditySnapshotAlpha
    );

    ImGui::EndChild();

    // Vertical Temperature Profile
    ImGui::BeginChild("TemperatureProfileChart", windChartSize, true);
    ImGui::Text("Vertical Profile");
    ImGui::TextDisabled("Altitude vs Temperature");
    ImGui::Separator();
    if (ImGui::Button("Generate##Profile"))
        state.requestTemperatureProfile = true;

    ImGui::EndChild();

    ImGui::End();


}