# 003. Home-screen engine handoff

- **Status:** open. Stage 1 does not implement this.
- **Date:** 2026-12-14

## Context

A home-screen title on this SDK path has to be a freestanding executable. The payload runtime expects arguments from a loader and does not emit the process-parameter segment a home-screen executable needs. The manager uses libc, sockets, and threads, so it cannot be that freestanding eboot.

Stage 1 only proves that a Velocity-owned freestanding eboot can launch and write `/data/velocity/launch.log`. That launch does not start the manager. `hardware_verified` stays false.

## Decision still needed

After a recorded Stage 1 launch, choose how opening Velocity brings the manager up. The two options under consideration are:

1. A Velocity-owned minimal loader inside the launched process that starts the manager image.
2. A documented handoff to a payload loader that is already running.

Neither option is chosen here. SDK sample sources stay out of this repository. Docs still do not describe how to install or start a loader.

## Consequences

- Stage 1 docs must not say the home-screen app starts the manager.
- A successful launch log is not a manager result and is not a hardware-verified manager run.
- The product dashboard URL stays `http://<ps5-ip>:8888` once a later stage starts the manager from that launch.
