
#include "CoarseWaterConverter.h"
#include "Vertex.h"

#include <fstream>
#include <iostream>
#include <string>
#include <sstream>
#include <cstdint>
#include <vector>

constexpr uint32_t COARSE_WATER_FILE_MAGIC = 0x50415254;

bool CoarseWaterConverter::convert(
    const std::string& inputPath,
    const std::string& outputPath)
{
    // Open the input .dat file
    std::ifstream inputFile(inputPath);

    if (!inputFile.is_open())
    {
        std::cerr << "Failed to open input file: "
            << inputPath << '\n';

        return false;
    }

    std::cout << "Successfully opened: "
        << inputPath << '\n';

    std::string line;

    // Read the first metadata line
    std::getline(inputFile, line);

    std::istringstream frameStream(line);

    std::string marker;
    std::string datasetName;
    std::string frameText;
    std::string timeText;

    frameStream >> marker >> datasetName >> frameText >> timeText;

    CoarseWaterFileHeader header{};

    header.version = 1;

    // Extract the numeric values after '='
    header.frame = std::stoul(frameText.substr(frameText.find('=') + 1));
    header.time = std::stof(timeText.substr(timeText.find('=') + 1));

    // Read the second metadata line
    std::getline(inputFile, line);

    std::istringstream gridStream(line);

    std::string gridText;
    gridStream >> marker >> gridText;

    header.gridStep = std::stof(gridText.substr(gridText.find('=') + 1));

    std::cout << "Frame: " << header.frame << '\n';
    std::cout << "Time: " << header.time << '\n';
    std::cout << "Grid step: " << header.gridStep << '\n';

    std::vector<CoarseWater> particles;//Stores all the particles we read from the file.

    //Reads the file one line at a time until there are no more lines.
    while (std::getline(inputFile, line)) 
    {
        // Skip empty lines and comments
        if (line.empty() || line[0] == '#')
            continue;

        std::istringstream particleStream(line);

        CoarseWater particle{};

        //Extracts the nine values from the text row and places them into the corresponding struct members.
        if (!(particleStream
            >> particle.ix
            >> particle.iy
            >> particle.iz
            >> particle.qLiquid
            >> particle.dropSize
            >> particle.velocity[0]
            >> particle.velocity[1]
            >> particle.velocity[2]
            >> particle.temperature))
        {
            std::cerr << "Invalid particle data: " << line << '\n';
            return false;
        }

        particles.push_back(particle); //Adds the completed particle to our vector.
    }

    header.particleCount = static_cast<uint32_t>(particles.size());

    header.magic = COARSE_WATER_FILE_MAGIC;
    header.version = 1;
    header.particleCount = static_cast<uint32_t>(particles.size());

    std::ofstream outputFile(
        outputPath,
        std::ios::binary | std::ios::out
    );

    if (!outputFile.is_open())
    {
        std::cerr << "Failed to create output file: "
            << outputPath << '\n';

        return false;
    }

    // Write header
    outputFile.write(
        reinterpret_cast<const char*>(&header),
        sizeof(CoarseWaterFileHeader)
    );

    // Write all particle records
    outputFile.write(
        reinterpret_cast<const char*>(particles.data()),
        particles.size() * sizeof(CoarseWater)
    );

    if (!outputFile.good())
    {
        std::cerr << "Failed while writing binary file!\n";
        return false;
    }

    outputFile.close();

    std::cout << "Binary file created: " << outputPath << '\n';

    return true;
}
