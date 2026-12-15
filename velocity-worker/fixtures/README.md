# Fixtures

Phase 1 tests generate synthetic fixtures at runtime in `/tmp`. That keeps this directory free of binary blobs and of any real save data.

Covered shapes:

- synthetic `PARAM.SFO`
- truncated SFO
- stored ZIP with a safe member
- ZIP with a `../` member path
- header-only PS5 image (`0x02` first byte, 4096 bytes)
- SARC0006-shaped PS5 image geometry (`8388608` bytes, 64 KiB blocks, `fs_ext` 64) generated at test runtime

Do not add real user saves here.
