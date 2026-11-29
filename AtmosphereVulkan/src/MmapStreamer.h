#pragma once

#include <cstddef>
#include <string>

class MmapStreamer
{
private:
	void* mappedData = nullptr; //This will point to the beginning of the mapped file in CPU virtual memory
	size_t mappedSize = 0; //Stores the total number of bytes mapped.

	// Platform-specific file handles, select the correct members for each operating system.
#ifdef _WIN32
	void* fileHandle = nullptr; //handle to the opened file.
	void* mappingHandle = nullptr; //handle to the file mapping object
#else
	int fileDescriptor = -1; //identifies the opened file.
#endif

public:
	MmapStreamer() = default;

	~MmapStreamer();

	// Prevent accidental copying of operating-system resources
	MmapStreamer(const MmapStreamer&) = delete;
	MmapStreamer& operator=(const MmapStreamer&) = delete;

	bool open(const std::string& filePath);

	void close();

	const void* data() const;
	size_t size() const;

	bool isOpen() const;
};