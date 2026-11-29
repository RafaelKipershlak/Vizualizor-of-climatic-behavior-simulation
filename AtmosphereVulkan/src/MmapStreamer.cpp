#include "MmapStreamer.h"

#include <iostream>

#ifdef _WIN32
	#define NOMINMAX
	#include <Windows.h>
#else
	#include <sys/mman.h>
	#include <sys/stat.h>
	#include <fcntl.h>
	#include <unistd.h>
#endif

bool MmapStreamer::open(const std::string& filePath)
{
	// close previos mapping, if one exists
	close();

#ifdef _WIN32
	// 1. open the file
	HANDLE file = CreateFileA(
		filePath.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr
	);

	if (file == INVALID_HANDLE_VALUE)
	{
		std::cerr << "Failed to open file!\n";
		return false;
	}

	fileHandle = file;

	// 2. Get the file size
	LARGE_INTEGER fileSize;

	if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart <= 0)
	{
		std::cerr << "Invalid file size!\n";
		close();
		return false;
	}

	mappedSize = static_cast<size_t>(fileSize.QuadPart);

	// 3. create the file mapping object
	HANDLE mapping = CreateFileMappingA(
		file,
		nullptr,
		PAGE_READONLY,
		0,
		0,
		nullptr
	);

	if (mapping == nullptr)
	{
		std::cerr << "Failed to create file mapping!\n";
		close();
		return false;
	}

	mappingHandle = mapping;

	// 4. map the data into virtual memory
	mappedData = MapViewOfFile(
		mapping,
		FILE_MAP_READ, //our mapping is read-only. we dont want the application accidentally modifying the original data file
		0,
		0,
		0
	);

	if (mappedData == nullptr)
	{
		std::cerr << "Failed to map file into memory!\n";
		close();
		return false;
	}

	std::cout << "Successfully mapped file: "
		<< filePath << '\n';

	return true;
#else

	// 1. open the file
	fileDescriptor = ::open(filePath.c_str(), O_RDONLY);

	if (fileDescriptor == -1)
	{
		std::cerr << "Failed to open file!\n";
		return false;
	}

	// 2. get the file size
	struct stat fileInfo {};

	if (fstat(fileDescriptor, &fileInfo) == -1 ||
		fileInfo.st_size <= 0)
	{
		std::cerr << "Invalid file size!\n";
		close();
		return false;
	}

	mappedSize = static_cast<size_t>(fileInfo.st_size);

	// 3. map the file into virtual memory
	mappedData = mmap(
		nullptr, //Let the operating system choose the virtual address.
		mappedSize, // 	Number of bytes to map.
		PROT_READ, // Allow reading the mapped data.
		MAP_PRIVATE, // Private mapping; modifications aren't written back to the file.
		fileDescriptor, // The opened file.
		0 // Start mapping from the beginning of the file.
	);

	if (mappedData == MAP_FAILED)
	{
		mappedData = nullptr;

		std::cerr << "Failed to map file into memory!\n";
		close();
		return false;
	}

	std::cout << "Successfully mapped file: "
		<< filePath << '\n';

	return true;

#endif
}


void MmapStreamer::close()
{
#ifdef _WIN32

	if (mappedData != nullptr)
	{
		UnmapViewOfFile(mappedData);
		mappedData = nullptr;
	}

	if (mappingHandle != nullptr)
	{
		CloseHandle(static_cast<HANDLE>(mappingHandle));
		mappingHandle = nullptr;
	}

	if (fileHandle != nullptr)
	{
		CloseHandle(static_cast<HANDLE>(fileHandle));
		fileHandle = nullptr;
	}

#else

	if (mappedData != nullptr)
	{
		munmap(mappedData, mappedSize);
		mappedData = nullptr;
	}

	if (fileDescriptor != -1)
	{
		::close(fileDescriptor);
		fileDescriptor = -1;
	}

#endif
	mappedSize = 0;
}

MmapStreamer::~MmapStreamer()
{
	close();
}

const void* MmapStreamer::data() const
{
	return mappedData;
}

size_t MmapStreamer::size() const
{
	return mappedSize;
}

bool MmapStreamer::isOpen() const
{
	return mappedData != nullptr;
}
