#pragma once
namespace inbox {
// Main loop only. Returns true after a newly committed history entry.
bool poll(bool online, bool pause);
}
