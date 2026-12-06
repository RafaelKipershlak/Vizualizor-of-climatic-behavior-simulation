
#pragma once

#include <cstdint>
#include <stdexcept>
#include <algorithm>

class FrameManager
{
public:
    struct BufferFrame
    {
        uint32_t frameIndex;
        uint64_t timestamp;
    };

private:
    BufferFrame bufferFrames[3]{};

    // 0 = A/B, 1 = B/C, 2 = C/A
    uint32_t activePairIndex = 0;

public:
    FrameManager(
        uint64_t timestamp0,
        uint64_t timestamp1,
        uint64_t timestamp2)
    {
        bufferFrames[0] = { 0, timestamp0 };
        bufferFrames[1] = { 1, timestamp1 };
        bufferFrames[2] = { 2, timestamp2 };
    }

    uint32_t getActivePairIndex() const
    {
        return activePairIndex;
    }

    const BufferFrame& getFirstFrame() const
    {
        return bufferFrames[activePairIndex];
    }

    const BufferFrame& getSecondFrame() const
    {
        return bufferFrames[(activePairIndex + 1) % 3];
    }

    uint32_t getAvailableBufferIndex() const
    {
        return (activePairIndex + 2) % 3;
    }

    void advancePair()
    {
        activePairIndex = (activePairIndex + 1) % 3;
    }

    /**
    * @brief Updates the metadata of the buffer that is not part of the
    *        currently active interpolation pair.
    *
    * @param frameIndex The index of the new simulation frame uploaded
    *                   into the available buffer.
    * @param timestamp  The timestamp associated with the new simulation frame.
    *
    * @throws std::runtime_error If the new frame does not come after the
    *                            currently active pair.
    */
    void setAvailableBufferFrame(
        uint32_t frameIndex,
        uint64_t timestamp)
    {
        // Find the buffer not used by the active pair.
        uint32_t bufferIndex = getAvailableBufferIndex();

        // The new frame must come after the active pair.
        const BufferFrame& secondFrame = getSecondFrame();

        if (frameIndex <= secondFrame.frameIndex ||
            timestamp <= secondFrame.timestamp)
        {
            throw std::runtime_error("Invalid next simulation frame.");
        }

        bufferFrames[bufferIndex] = {
            frameIndex,
            timestamp
        };
    }


    /**
    * @brief Calculates the interpolation factor between the currently active
    *        pair of simulation frames.
    *
    * @param simulationTime The current simulation timestamp.
    *
    * @return float A value between 0.0 and 1.0:
    *               0.0 = first frame,
    *               1.0 = second frame,
    *               values in between = interpolated state.
    */
    float getAlpha(double simulationTime) const
    {
        const BufferFrame& first = getFirstFrame();
        const BufferFrame& second = getSecondFrame();

        if (second.timestamp <= first.timestamp)
            throw std::runtime_error("Invalid active frame timestamps.");

        double alpha =
            (simulationTime - static_cast<double>(first.timestamp)) /
            static_cast<double>(second.timestamp - first.timestamp);

        return static_cast<float>(std::clamp(alpha, 0.0, 1.0));
    }

    /**
    * @brief Resets the frame manager to its initial three-frame arrangement.
    *
    * @param timestamp0 Timestamp of Frame 0.
    * @param timestamp1 Timestamp of Frame 1.
    * @param timestamp2 Timestamp of Frame 2.
    */
    void reset(
        uint64_t timestamp0,
        uint64_t timestamp1,
        uint64_t timestamp2)
    {
        bufferFrames[0] = { 0, timestamp0 };
        bufferFrames[1] = { 1, timestamp1 };
        bufferFrames[2] = { 2, timestamp2 };

        activePairIndex = 0;
    }
};
