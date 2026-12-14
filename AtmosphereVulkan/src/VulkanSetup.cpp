#include "VulkanSetup.h"
#include <set>

VulkanSetup::VulkanSetup(uint32_t extensionCount, const char** extensions)
{
	
	if (extensionCount == 0 || extensions == nullptr)
	{
		std::cout << "No instance extensions requested.\n";
	}

	// =========================
	// 1. creating an instance
	// =========================

	std::vector<const char*> requiredExtensions;

	if (extensions != nullptr && extensionCount > 0)
    {
        requiredExtensions.assign(extensions, extensions + extensionCount);
    }

#ifdef __APPLE__
	requiredExtensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
	requiredExtensions.push_back("VK_KHR_get_physical_device_properties2");
#endif

	// Specify Vulkan 1.3 so Dynamic Rendering and Synchronization2 work on Mac & Windows
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "4D Climate Visualizer";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "ClimateVulkanEngine";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

	VkInstanceCreateInfo instanceInfo{};
	instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	instanceInfo.pApplicationInfo = &appInfo;

#ifdef __APPLE__
	instanceInfo.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
	instanceInfo.enabledExtensionCount = static_cast<uint32_t>(requiredExtensions.size());
	instanceInfo.ppEnabledExtensionNames =requiredExtensions.data();

	VkResult result = vkCreateInstance(&instanceInfo, nullptr, &instance);

	if (result != VK_SUCCESS) {
		std::cout << "Falid to create instance\n";
		instance = VK_NULL_HANDLE; // Guard against garbage handle state
		return;
	}

	std::cout << "Vulkan instance created successfully!\n";

	// =========================
	// 2. select the GPU
	// =========================
	result = vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);

	if (result != VK_SUCCESS || deviceCount == 0)
	{
		std::cout << "No Vulkan-compatible GPU found!\n";
		return;
	}

	std::cout << "Number of GPUs found: " << deviceCount << "\n\n";

	std::vector<VkPhysicalDevice> devices(deviceCount);

	result = vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());
	if (result != VK_SUCCESS)
	{
		std::cout << "Fialed to put devices in a vector!\n";
		return;
	}

	physicalGPU = devices[0];

	// Prefer a discrete GPU on Windows laptops with dual Intel/AMD + NVIDIA GPUs
	for (const auto& candidate : devices)
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(candidate, &props);
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        {
            physicalGPU = candidate;
            break;
        }
    }

	VkPhysicalDeviceProperties physicalGPUprop{};

	vkGetPhysicalDeviceProperties(physicalGPU, &physicalGPUprop);

	std::cout << "GPU: " << physicalGPUprop.deviceName << "\n";

	// =====================================================
	// 3. Find Queue Family
	// =====================================================

	vkGetPhysicalDeviceQueueFamilyProperties(physicalGPU, &queueFamilyCount, nullptr);

	std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(physicalGPU, &queueFamilyCount, queueFamilies.data());

	for (uint32_t i = 0; i < queueFamilyCount; i++)
	{
		bool hasGraphics = (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        bool hasCompute  = (queueFamilies[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
        bool hasTransfer = (queueFamilies[i].queueFlags & VK_QUEUE_TRANSFER_BIT) != 0;

        if (hasGraphics && graphicsFamily == UINT32_MAX)
        {
            graphicsFamily = i;
        }
        // Prefer a graphics+compute unified family or dedicated compute
        if (hasCompute && computeFamily == UINT32_MAX)
        {
            computeFamily = i;
        }
        // Prefer a DEDICATED transfer queue family (Transfer YES, Graphics NO) for Figure 4 async streaming
        if (hasTransfer && !hasGraphics && transferFamily == UINT32_MAX)
        {
            transferFamily = i;
        }
	}

	if (computeFamily == UINT32_MAX)  computeFamily = graphicsFamily;
    if (transferFamily == UINT32_MAX) transferFamily = graphicsFamily;

	if (graphicsFamily == UINT32_MAX || computeFamily == UINT32_MAX)
	{
		std::cout << "GPU does not support the required graphics/compute queues!\n";
		return;
	}

	if ((queueFamilies[graphicsFamily].queueFlags &
		VK_QUEUE_COMPUTE_BIT) == 0)
	{
		std::cout << "Graphics queue does not support compute operations!\n";
		return;
	}

	std::cout << "Queue Families Selected -> Graphics: " << graphicsFamily
              << " | Compute: " << computeFamily
              << " | Transfer: " << transferFamily << "\n";

	// =====================================================
	// 4. Create the logical device and queue.
	// =====================================================

	std::set<uint32_t> uniqueQueueFamilies = { graphicsFamily, computeFamily, transferFamily };
	std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
	//Create Queue
	float queuePriority = 1.0f;

	for (uint32_t qFamily : uniqueQueueFamilies)
    {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = qFamily;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueInfo);
    }

	// Enable BOTH Synchronization2 (for Sync::bufferBarrier) AND Dynamic Rendering
    VkPhysicalDeviceSynchronization2Features sync2Features{};
    sync2Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2Features.synchronization2 = VK_TRUE;
	//Create Logical Device
	
	// for enabling dynamic rendering
	VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures{};
	dynamicRenderingFeatures.sType =
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;

	dynamicRenderingFeatures.dynamicRendering = VK_TRUE;
	dynamicRenderingFeatures.pNext = &sync2Features;

	const char* deviceExtensions[] =
	{
		VK_KHR_SWAPCHAIN_EXTENSION_NAME
		#ifdef __APPLE__
		, "VK_KHR_portability_subset"
		#endif
	};

	VkDeviceCreateInfo deviceInfo{};
	deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	deviceInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
	deviceInfo.pQueueCreateInfos = queueCreateInfos.data();
	deviceInfo.enabledExtensionCount = sizeof(deviceExtensions) / sizeof(deviceExtensions[0]);
	deviceInfo.ppEnabledExtensionNames = deviceExtensions;
	deviceInfo.pNext = &dynamicRenderingFeatures; // enable dynamic rendering

	result = vkCreateDevice(physicalGPU, &deviceInfo, nullptr, &device);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to create logical device!\n";
		device = VK_NULL_HANDLE; // Guard against garbage handle state
		return;
	}

	std::cout << "Logical device created successfully!\n";

	// Get Graphics Queue
	vkGetDeviceQueue(device, graphicsFamily, 0, &graphicsQueue);
    vkGetDeviceQueue(device, computeFamily, 0, &computeQueue);
    vkGetDeviceQueue(device, transferFamily, 0, &transferQueue);

	// Main Command Pool (with RESET_COMMAND_BUFFER_BIT so StartRecording works!)
	VkCommandPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	poolInfo.queueFamilyIndex = graphicsFamily;
	poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

	if (vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool) != VK_SUCCESS)
    {
        std::cout << "Failed to create main command pool!\n";
        commandPool = VK_NULL_HANDLE;
        return;
    }

	
	std::cout << "Command pool created successfully!\n";

	// Dedicated Compute Command Pool
	VkCommandPoolCreateInfo computePoolInfo{};
	computePoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
	computePoolInfo.queueFamilyIndex = computeFamily;
	computePoolInfo.flags =
		VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT |
		VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;

	if (vkCreateCommandPool(
		device,
		&computePoolInfo,
		nullptr,
		&computeCommandPool) != VK_SUCCESS)
	{
		throw std::runtime_error(
			"Failed to create compute command pool!"
		);
	}

	std::cout << "Compute command pool created successfully!\n";

	// Dedicated Transfer Command Pool for Async Loader Thread (Figure 4)
	VkCommandPoolCreateInfo transferPoolInfo{};
    transferPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    transferPoolInfo.queueFamilyIndex = transferFamily;
    transferPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;

    if (vkCreateCommandPool(device, &transferPoolInfo, nullptr, &transferCommandPool) != VK_SUCCESS)
    {
        std::cout << "Failed to create transfer command pool!\n";
        transferCommandPool = VK_NULL_HANDLE;
        return;
    }

    std::cout << "Transfer command pool created successfully!\n";
}

bool VulkanSetup::createCommandBuffers(uint32_t count) {
	
	if (commandPool == VK_NULL_HANDLE) {
		std::cout << "Cannot allocate command buffers: Command pool is null!\n";
		return false;
	}

	// Clean up old command buffers if re-allocating
	if (!commandBuffers.empty()) {
		vkFreeCommandBuffers(device, commandPool, static_cast<uint32_t>(commandBuffers.size()), commandBuffers.data());
		commandBuffers.clear();
	}

	// =====================================================
	// 5. Creating a command buffers
	// =====================================================
	commandBuffers.resize(count);

	VkCommandBufferAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocInfo.commandPool = commandPool;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; // A primary command buffer can be submitted directly to a queue
	allocInfo.commandBufferCount = count;

	VkResult result = vkAllocateCommandBuffers(
		device,
		&allocInfo,
		commandBuffers.data()
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to allocate command buffer!\n";
		return false;
	}

	std::cout << "Command buffer allocated successfully!\n";
	return true;
}
bool VulkanSetup::createComputeCommandBuffers(uint32_t count)
{
	if (computeCommandPool == VK_NULL_HANDLE)
		return false;

	if (count == 0)
		return false;

	// Free previously allocated command buffers.
	if (!computeCommandBuffers.empty())
	{
		vkFreeCommandBuffers(
			device,
			computeCommandPool,
			static_cast<uint32_t>(computeCommandBuffers.size()),
			computeCommandBuffers.data()
		);

		computeCommandBuffers.clear();
	}

	computeCommandBuffers.resize(count);

	VkCommandBufferAllocateInfo allocInfo{};

	allocInfo.sType =
		VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;

	allocInfo.commandPool = computeCommandPool;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocInfo.commandBufferCount = count;

	VkResult result = vkAllocateCommandBuffers(
		device,
		&allocInfo,
		computeCommandBuffers.data()
	);

	if (result != VK_SUCCESS)
	{
		computeCommandBuffers.clear();
		return false;
	}

	std::cout << "Compute command buffers allocated successfully!\n";

	return true;
}

bool VulkanSetup::StartRecording(uint32_t bufferIndex) {
	// Check if command buffer was allocated successfully
	if (bufferIndex >= commandBuffers.size()) {
		std::cout << "Invalid command buffer index: " << bufferIndex << "\n";
		return false;
	}

	// Reset buffer before re-recording
	VkResult result = vkResetCommandBuffer(commandBuffers[bufferIndex], 0);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to reset command buffer "
			<< bufferIndex << "!\n";
		return false;
	}

	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	// Flags control behavior:
	// VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT means the buffer will be re-recorded after execution
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

	result = vkBeginCommandBuffer(commandBuffers[bufferIndex], &beginInfo);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to begin recording command buffer " << bufferIndex << "!\n";
		return false;
	}

	//std::cout << "Command buffer " << bufferIndex << " recording started!\n";
	return true;
}

bool VulkanSetup::StopRecording(uint32_t bufferIndex) {

	if (bufferIndex >= commandBuffers.size()) {
		std::cout << "Invalid command buffer index: " << bufferIndex << "\n";
		return false;
	}

	//finished recording the buffer
	VkResult result = vkEndCommandBuffer(commandBuffers[bufferIndex]);
	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to end command buffer " << bufferIndex << "!\n";
		return false;
	}

	//std::cout << "Command buffer " << bufferIndex << " recording finished!\n";
	return true;
}

bool VulkanSetup::StartComputeRecording(uint32_t bufferIndex)
{
	if (bufferIndex >= computeCommandBuffers.size())
	{
		std::cout << "Invalid compute command buffer index!\n";
		return false;
	}

	vkResetCommandBuffer(computeCommandBuffers[bufferIndex], 0);

	VkCommandBufferBeginInfo beginInfo{};

	beginInfo.sType =
		VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

	VkResult result = vkBeginCommandBuffer(
		computeCommandBuffers[bufferIndex],
		&beginInfo
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to begin compute command buffer recording!\n";
		return false;
	}

	std::cout << "Compute command buffer recording started!\n";

	return true;
}

bool VulkanSetup::StopComputeRecording(uint32_t bufferIndex)
{
	if (bufferIndex >= computeCommandBuffers.size())
	{
		std::cout << "Invalid compute command buffer index!\n";
		return false;
	}

	VkResult result = vkEndCommandBuffer(
		computeCommandBuffers[bufferIndex]
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to finish compute command buffer recording!\n";
		return false;
	}

	std::cout << "Compute command buffer recording finished!\n";

	return true;
}

void VulkanSetup::submitCommandBuffer(
	uint32_t bufferIndex,
	VkSemaphore waitSemaphore,
	VkSemaphore signalSemaphore,
	VkFence fence)
{
	if (bufferIndex >= commandBuffers.size()) {
		throw std::runtime_error("Invalid command buffer index!");
	}

	VkPipelineStageFlags waitStages[] = {
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
	};

	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

	if (waitSemaphore != VK_NULL_HANDLE)
	{
		submitInfo.waitSemaphoreCount = 1;
		submitInfo.pWaitSemaphores = &waitSemaphore;
		submitInfo.pWaitDstStageMask = waitStages;
	}

	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commandBuffers[bufferIndex];

	if (signalSemaphore != VK_NULL_HANDLE)
	{
		submitInfo.signalSemaphoreCount = 1;
		submitInfo.pSignalSemaphores = &signalSemaphore;
	}

	// Reset the fence only when the command buffer is ready to be submitted.
	if (fence != VK_NULL_HANDLE)
	{
		VkResult result = vkResetFences(device, 1, &fence);

		if (result != VK_SUCCESS)
			throw std::runtime_error("Failed to reset frame fence!");
	}

	VkResult result = vkQueueSubmit(
		graphicsQueue,
		1,
		&submitInfo,
		fence
	);

	if (result != VK_SUCCESS)
		throw std::runtime_error("Failed to submit command buffer!");
}

void VulkanSetup::submitComputeCommandBuffer(
	uint32_t bufferIndex,
	VkSemaphore waitSemaphore,
	VkSemaphore signalSemaphore,
	VkFence fence)
{
	if (bufferIndex >= computeCommandBuffers.size())
	{
		std::cout << "Invalid compute command buffer index!\n";
		return;
	}

	VkPipelineStageFlags waitStages[] =
	{
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
	};

	VkSubmitInfo submitInfo{};

	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

	if (waitSemaphore != VK_NULL_HANDLE)
	{
		submitInfo.waitSemaphoreCount = 1;
		submitInfo.pWaitSemaphores = &waitSemaphore;
		submitInfo.pWaitDstStageMask = waitStages;
	}

	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &computeCommandBuffers[bufferIndex];

	if (signalSemaphore != VK_NULL_HANDLE)
	{
		submitInfo.signalSemaphoreCount = 1;
		submitInfo.pSignalSemaphores = &signalSemaphore;
	}

	VkResult result = vkQueueSubmit(
		computeQueue,
		1,
		&submitInfo,
		fence
	);

	if (result != VK_SUCCESS)
	{
		throw std::runtime_error("Failed to submit compute command buffer!");
	}
}

/**
 * @brief Allocates a primary upload command buffer for a specified slot.
 *
 * @param slotIndex Index of the upload slot.
 * @return true if allocation succeeds; otherwise, false.
 */
bool VulkanSetup::createUploadCommandBuffer(uint32_t slotIndex)
{
	if (device == VK_NULL_HANDLE || commandPool == VK_NULL_HANDLE)
	{
		std::cout << "Cannot allocate upload command buffer: invalid device or command pool!\n";
		return false;
	}

	if (slotIndex >= UPLOAD_SLOT_COUNT)
	{
		std::cout << "Invalid upload slot index!\n";
		return false;
	}

	// Avoid allocating the same slot more than once.
	if (uploadCommandBuffers[slotIndex] != VK_NULL_HANDLE)
		return true;

	VkCommandBufferAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocInfo.commandPool = commandPool;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocInfo.commandBufferCount = 1;

	VkResult result = vkAllocateCommandBuffers(
		device,
		&allocInfo,
		&uploadCommandBuffers[slotIndex]
	);

	if (result != VK_SUCCESS)
	{
		uploadCommandBuffers[slotIndex] = VK_NULL_HANDLE;
		std::cout << "Failed to allocate upload command buffer!\n";
		return false;
	}

	std::cout << "Upload command buffer for slot "
		<< slotIndex << " allocated successfully!\n";

	return true;
}

/**
 * @brief Creates a signaled completion fence for a specified upload slot.
 *
 * @param slotIndex Index of the upload slot.
 * @return true if creation succeeds; otherwise, false.
 */
bool VulkanSetup::createUploadFence(uint32_t slotIndex)
{
	if (device == VK_NULL_HANDLE)
	{
		std::cout << "Cannot create upload fence: device is null!\n";
		return false;
	}

	if (slotIndex >= UPLOAD_SLOT_COUNT)
	{
		std::cout << "Invalid upload slot index!\n";
		return false;
	}

	// Avoid creating the same fence more than once.
	if (uploadFences[slotIndex] != VK_NULL_HANDLE)
		return true;

	VkFenceCreateInfo fenceInfo{};
	fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

	VkResult result = vkCreateFence(
		device,
		&fenceInfo,
		nullptr,
		&uploadFences[slotIndex]
	);

	if (result != VK_SUCCESS)
	{
		uploadFences[slotIndex] = VK_NULL_HANDLE;
		std::cout << "Failed to create upload fence!\n";
		return false;
	}

	std::cout << "Upload fence for slot "
		<< slotIndex << " created successfully!\n";

	return true;
}

/**
 * @brief Begins recording commands into an upload slot.
 *
 * Waits for that slot's previous upload to finish before resetting and
 * reusing its command buffer.
 *
 * @param slotIndex Index of the upload slot.
 * @return true if recording begins successfully; otherwise, false.
 */
bool VulkanSetup::StartUploadRecording(uint32_t slotIndex)
{
	if (device == VK_NULL_HANDLE ||
		slotIndex >= UPLOAD_SLOT_COUNT ||
		uploadCommandBuffers[slotIndex] == VK_NULL_HANDLE ||
		uploadFences[slotIndex] == VK_NULL_HANDLE)
	{
		std::cout << "Invalid upload slot or Vulkan handles!\n";
		return false;
	}

	// Wait only for this slot's previous upload.
	VkResult result = vkWaitForFences(
		device,
		1,
		&uploadFences[slotIndex],
		VK_TRUE,
		UINT64_MAX
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to wait for upload fence!\n";
		return false;
	}

	// Reset this slot's command buffer for reuse.
	result = vkResetCommandBuffer(uploadCommandBuffers[slotIndex], 0);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to reset upload command buffer!\n";
		return false;
	}

	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

	result = vkBeginCommandBuffer(
		uploadCommandBuffers[slotIndex],
		&beginInfo
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to begin upload command buffer recording!\n";
		return false;
	}

	return true;
}

/**
 * @brief Ends recording of an upload slot's command buffer.
 *
 * @param slotIndex Index of the upload slot.
 * @return true if recording ends successfully; otherwise, false.
 */
bool VulkanSetup::StopUploadRecording(uint32_t slotIndex)
{
	if (slotIndex >= UPLOAD_SLOT_COUNT ||
		uploadCommandBuffers[slotIndex] == VK_NULL_HANDLE)
	{
		std::cout << "Invalid upload command buffer!\n";
		return false;
	}

	VkResult result = vkEndCommandBuffer(
		uploadCommandBuffers[slotIndex]
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to finish upload command buffer recording!\n";
		return false;
	}

	return true;
}

/**
 * @brief Submits an upload slot's command buffer to the graphics queue.
 *
 * Resets the slot's fence before submission. The fence is signaled when
 * the GPU finishes executing this upload command buffer.
 *
 * @param slotIndex Index of the upload slot to submit.
 * @return true if submission succeeds; otherwise, false.
 */
bool VulkanSetup::submitUploadCommandBuffer(uint32_t slotIndex)
{
	if (device == VK_NULL_HANDLE ||
		graphicsQueue == VK_NULL_HANDLE ||
		slotIndex >= UPLOAD_SLOT_COUNT ||
		uploadCommandBuffers[slotIndex] == VK_NULL_HANDLE ||
		uploadFences[slotIndex] == VK_NULL_HANDLE)
	{
		std::cout << "Invalid upload slot or Vulkan handles!\n";
		return false;
	}

	// Reset only this slot's fence before submitting its command buffer.
	VkResult result = vkResetFences(
		device,
		1,
		&uploadFences[slotIndex]
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to reset upload fence!\n";
		return false;
	}

	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &uploadCommandBuffers[slotIndex];

	result = vkQueueSubmit(
		graphicsQueue,
		1,
		&submitInfo,
		uploadFences[slotIndex]
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to submit upload command buffer!\n";
		return false;
	}

	std::cout << "Upload command buffer for slot "
		<< slotIndex << " submitted successfully!\n";

	return true;
}

/**
 * @brief Checks whether an upload slot has completed its previous submission.
 *
 * @param slotIndex Index of the upload slot to check.
 * @return VK_SUCCESS if the slot is ready, VK_NOT_READY if its upload
 *         is still running, or an error code if the query fails.
 */
VkResult VulkanSetup::getUploadFenceStatus(uint32_t slotIndex) const
{
	if (device == VK_NULL_HANDLE ||
		slotIndex >= UPLOAD_SLOT_COUNT ||
		uploadFences[slotIndex] == VK_NULL_HANDLE)
	{
		return VK_ERROR_INITIALIZATION_FAILED;
	}

	return vkGetFenceStatus(device, uploadFences[slotIndex]);
}

/**
 * @brief Attempts to start recording an upload command buffer without waiting.
 *
 * @param slotIndex Index of the upload slot to use.
 *
 * @return VK_SUCCESS if recording started successfully,
 *         VK_NOT_READY if the previous upload is still running,
 *         or another Vulkan error code if an operation failed.
 */
VkResult VulkanSetup::TryStartUploadRecording(uint32_t slotIndex)
{
	if (device == VK_NULL_HANDLE ||
		slotIndex >= UPLOAD_SLOT_COUNT ||
		uploadCommandBuffers[slotIndex] == VK_NULL_HANDLE ||
		uploadFences[slotIndex] == VK_NULL_HANDLE)
	{
		return VK_ERROR_INITIALIZATION_FAILED;
	}

	// Check whether the previous upload has completed.
	VkResult result = vkGetFenceStatus(
		device,
		uploadFences[slotIndex]
	);

	if (result != VK_SUCCESS)
		return result;

	// Reset the command buffer only after its previous submission completed.
	result = vkResetCommandBuffer(
		uploadCommandBuffers[slotIndex],
		0
	);

	if (result != VK_SUCCESS)
		return result;

	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

	return vkBeginCommandBuffer(
		uploadCommandBuffers[slotIndex],
		&beginInfo
	);
}

VulkanSetup::~VulkanSetup() {
	std::cout << "\n";

	
	// ONLY destroy command pool if both device and commandPool exist!
	 if (device != VK_NULL_HANDLE) {
        if (transferCommandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, transferCommandPool, nullptr);
        }
        if (commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, commandPool, nullptr);
        }
		if (computeCommandPool != VK_NULL_HANDLE)
		{
			vkDestroyCommandPool(device, computeCommandPool, nullptr);
		}
		// Destroy all upload fences.
		for (VkFence fence : uploadFences)
		{
			if (fence != VK_NULL_HANDLE)
			{
				vkDestroyFence(device, fence, nullptr);
			}
		}

		if (analyticsFence != VK_NULL_HANDLE)
		{
			vkDestroyFence(device, analyticsFence, nullptr);
			analyticsFence = VK_NULL_HANDLE;
		}

        vkDestroyDevice(device, nullptr);
    }

	if (instance != VK_NULL_HANDLE) {
		vkDestroyInstance(instance, nullptr);
		std::cout << "Vulkan instance destroyed.\n";
	}
}

bool VulkanSetup::createAnalyticsCommandBuffer()
{
	if (device == VK_NULL_HANDLE ||
		commandPool == VK_NULL_HANDLE)
	{
		std::cout << "Cannot allocate analytics command buffer: invalid device or command pool!\n";
		return false;
	}

	if (analyticsCommandBuffer != VK_NULL_HANDLE)
	{
		std::cout << "Analytics command buffer already allocated!\n";
		return true;
	}

	VkCommandBufferAllocateInfo allocInfo{};
	allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocInfo.commandPool = commandPool;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocInfo.commandBufferCount = 1;

	VkResult result = vkAllocateCommandBuffers(
		device,
		&allocInfo,
		&analyticsCommandBuffer
	);

	if (result != VK_SUCCESS)
	{
		analyticsCommandBuffer = VK_NULL_HANDLE;
		std::cout << "Failed to allocate analytics command buffer!\n";
		return false;
	}

	std::cout << "Analytics command buffer allocated successfully!\n";
	return true;
}

bool VulkanSetup::createAnalyticsFence()
{
	if (device == VK_NULL_HANDLE)
	{
		std::cout << "Cannot create analytics fence: device is null!\n";
		return false;
	}

	if (analyticsFence != VK_NULL_HANDLE)
	{
		std::cout << "Analytics fence already created!\n";
		return true;
	}

	VkFenceCreateInfo fenceInfo{};
	fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

	VkResult result = vkCreateFence(
		device,
		&fenceInfo,
		nullptr,
		&analyticsFence
	);

	if (result != VK_SUCCESS)
	{
		analyticsFence = VK_NULL_HANDLE;
		std::cout << "Failed to create analytics fence!\n";
		return false;
	}

	std::cout << "Analytics fence created successfully!\n";
	return true;
}

bool VulkanSetup::StartAnalyticsRecording()
{
	if (analyticsRecording)
	{
		std::cerr << "Analytics command buffer is already recording.\n";
		return false;
	}

	if (analyticsSubmissionFailed)
	{
		std::cerr << "Analytics recording is disabled after submission failure.\n";
		return false;
	}

	if (device == VK_NULL_HANDLE ||
		analyticsCommandBuffer == VK_NULL_HANDLE ||
		analyticsFence == VK_NULL_HANDLE)
	{
		std::cout << "Invalid analytics Vulkan handles!\n";
		return false;
	}

	// Wait until the previous analytics submission has completed.
	VkResult result = vkWaitForFences(
		device,
		1,
		&analyticsFence,
		VK_TRUE,
		UINT64_MAX
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to wait for analytics fence!\n";
		analyticsSubmissionFailed = true;
		return false;
	}

	// Reset the command buffer only after its previous submission completed.
	result = vkResetCommandBuffer(analyticsCommandBuffer, 0);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to reset analytics command buffer!\n";
		analyticsSubmissionFailed = true;
		return false;
	}

	VkCommandBufferBeginInfo beginInfo{};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

	result = vkBeginCommandBuffer(
		analyticsCommandBuffer,
		&beginInfo
	);

	if (result != VK_SUCCESS)
	{
		std::cout << "Failed to begin analytics command buffer recording!\n";
		analyticsSubmissionFailed = true;
		return false;
	}

	analyticsRecording = true;
	analyticsCommandBufferReady = false;

	return true;
}

bool VulkanSetup::StopAnalyticsRecording()
{
	if (analyticsSubmissionFailed ||
		!analyticsRecording ||
		analyticsCommandBuffer == VK_NULL_HANDLE)
	{
		std::cerr << "Invalid analytics recording state!\n";
		return false;
	}

	VkResult result = vkEndCommandBuffer(analyticsCommandBuffer);

	if (result != VK_SUCCESS)
	{
		std::cerr << "Failed to finish analytics command buffer recording!\n";

		analyticsRecording = false;
		analyticsSubmissionFailed = true;
		return false;
	}

	analyticsRecording = false;
	analyticsCommandBufferReady = true;

	return true;
}

bool VulkanSetup::submitAnalyticsCommandBuffer()
{
	if (analyticsSubmissionFailed)
	{
		std::cerr
			<< "Analytics submission is disabled after a previous failure.\n";
		return false;
	}

	if (device == VK_NULL_HANDLE ||
		graphicsQueue == VK_NULL_HANDLE ||
		analyticsCommandBuffer == VK_NULL_HANDLE ||
		analyticsFence == VK_NULL_HANDLE)
	{
		std::cerr << "Invalid analytics submission handles!\n";
		return false;
	}

	if (analyticsRecording || !analyticsCommandBufferReady)
	{
		std::cerr << "Analytics command buffer is not ready for submission.\n";
		return false;
	}

	VkResult result = vkResetFences(
		device,
		1,
		&analyticsFence
	);

	if (result != VK_SUCCESS)
	{
		std::cerr << "Failed to reset analytics fence!\n";
		analyticsSubmissionFailed = true;
		return false;
	}

	VkSubmitInfo submitInfo{};
	submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &analyticsCommandBuffer;

	result = vkQueueSubmit(
		graphicsQueue,
		1,
		&submitInfo,
		analyticsFence
	);

	if (result != VK_SUCCESS)
	{
		std::cerr << "Failed to submit analytics command buffer!\n";

		analyticsSubmissionFailed = true;
		return false;
	}

	analyticsCommandBufferReady = false;

	return true;
}

bool VulkanSetup::waitForAnalyticsCompletion()
{
	if (device == VK_NULL_HANDLE ||
		analyticsFence == VK_NULL_HANDLE ||
		analyticsSubmissionFailed)
	{
		std::cerr << "Invalid analytics completion state!\n";
		return false;
	}

	VkResult result = vkWaitForFences(
		device,
		1,
		&analyticsFence,
		VK_TRUE,
		UINT64_MAX
	);

	if (result != VK_SUCCESS)
	{
		std::cerr << "Failed to wait for analytics completion!\n";
		analyticsSubmissionFailed = true;
		return false;
	}

	return true;
}