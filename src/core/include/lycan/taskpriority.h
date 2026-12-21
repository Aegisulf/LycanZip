#pragma once
namespace lycan {
// How much the machine may be used for a task. Only an executor that runs the work in its own process can honour it
// fully (7z.dll starts its own threads): Normal = as usual; BelowNormal = lower CPU priority; Background = Windows'
// background mode (low CPU, I/O and memory priority) plus efficiency mode (EcoQoS).
enum class TaskPriority { Normal, BelowNormal, Background };
}  // namespace lycan
