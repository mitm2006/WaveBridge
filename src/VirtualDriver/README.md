# WaveBridge Virtual Audio Driver (Future Scope)

This directory is reserved for a future custom kernel-mode WDM virtual audio driver
(e.g., based on Microsoft's SysVAD sample) to eliminate the third-party virtual audio
cable requirement.

For the MVP, WaveBridge outputs the mixed audio stream via standard WASAPI shared-mode
rendering to a user-installed virtual audio cable endpoint (such as VB-Audio VB-Cable
`CABLE Input`), exposing the paired recording endpoint (`CABLE Output`) as the virtual
microphone for applications like Discord, Zoom, and OBS.
