# yyjson 0.13.0

Unmodified upstream files from [yyjson](https://github.com/ibireme/yyjson/tree/6447536015f3d600f3d65323b10976103b337ca7), tag `0.13.0`, commit `6447536015f3d600f3d65323b10976103b337ca7`. Retrieved 2026-10-31. MIT license in LICENSE must accompany redistribution.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| yyjson.c | 424765 | D2D58EF0A3B2267862DC363832C4F3185FD375AEA933D5D3419D1A940D6ECE2E |
| yyjson.h | 330896 | EF803CDA5C06B8962FACE6DFA39C3284B3BCF3E73F4D7317664690CC779679CA |
| LICENSE | 1084 | 45E384D3D52C73CBA3A64D6E6C25D47CD738CD8A55C30629E3201046EDA62947 |

No C/C++ JSON dependency existed in this checkout. Use the standalone reader instead of writing a JSON parser or adding a runtime/framework. Compile as C++ using existing MSVC, static CRT; disable writer, incremental reader, file APIs, utilities, nonstandard JSON and fast floating-point conversion; retain UTF-8 validation and cap reader depth at 32. Source size is not linked binary size. The product and its tests use this reader. The build copies the license into its license directory. No network access is needed at build time.
