# miniz 3.1.2 (read-only static subset)

Source: [upstream fixed commit](https://github.com/richgel999/miniz/tree/77d0dce8627735138c51770d1799a1ef48f2117d), tag `3.1.2`, retrieved 2026-10-31. Upstream files remain unmodified. The MIT-style LICENSE is retained; source files also contain their original notices. `miniz_export.h` is a local, empty-export equivalent of the generated static-library header.

Compile only miniz.c, miniz_tinfl.c, miniz_zip.c with existing MSVC C++20/static CRT. Disable stdio, time, compression, archive writing (implied by MINIZ_NO_DEFLATE_APIS), zlib API and zlib-compatible names. miniz_tdef.h is retained because upstream miniz.h includes it; its implementation is not built. Build uses these vendored files and requires no download.

The package layer uses the ZIP reader for central metadata and tinfl for bounded raw-deflate output. It independently checks paths, headers, descriptors, exact compressed/output byte counts and CRC, including zero-length files. It does not call miniz filesystem extraction, restore archive attributes or use its ZIP writer.

| Upstream file | SHA-256 |
| --- | --- |
| miniz.c | F23204EFEE2BFAFFB72A974D2E28C64C3C1D9787144B5C5890F129C465E467BD |
| miniz.h | F0B67217BDD8E45B74EB9B7C2C7AE20ED6760A1D76F3276B93617039EBD082DF |
| miniz_common.h | F1BA29821C8CAEF83585B328196AA346C5DA7C82890A70A3D10D77C6CEC0ED39 |
| miniz_tinfl.c | 2296EBD21EF9AF5EBBEFD5B454D4BB67D8FB4AF2D24945E7FB32114374F75A76 |
| miniz_tinfl.h | DA4850920FDF09F8877D9AFFABE1EBBA1852CE4B1EBBD121F2BA7A7EA8E57E5D |
| miniz_tdef.h | D62DA02953C3834DFCBDE4DB026C6D9345013EF9B0E53185131016A3A4E48C33 |
| miniz_zip.c | B70E502C425E2A31146178C1466DCCAF1874390009950774BE2BE9BD4EC908A9 |
| miniz_zip.h | B062A5DEF545445C73FD1D664E35A89165DFB0D996AB848F507244E819CFCF04 |
| LICENSE | 0115478D567121238CF6CC1C0C361926CF07A49D9E4C9E66DA97FAC6A01646B3 |

Windows targets use this subset through the package reader. The build copies the license into its license directory.
