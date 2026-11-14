<p align="center">
  <a href="https://docs.modsharp.net/">
    <img src="docfx/images/modsharp.svg" width="184" height="184" alt="modsharp">
  </a>
</p>

<div align="center">

# ModSharp

Modern Source 2 Modding Solution,  
has served over 4 million players since Sep 2023.

[![Release](https://img.shields.io/github/v/release/Kxnrl/modsharp-public?style=for-the-badge&label=Release)](https://github.com/Kxnrl/modsharp-public/releases/)
[![NuGet](https://img.shields.io/nuget/v/ModSharp.Sharp.Shared?style=for-the-badge&label=NuGet)](https://www.nuget.org/packages/ModSharp.Sharp.Shared/)

<p>
  <a href="https://docs.modsharp.net/" style="width: 168px">Documentation</a>
  ·
  <a href="https://github.com/Kxnrl/modsharp-public/releases/" style="width: 168px">Download</a>
  ·
  <a href="https://docs.modsharp.net/" style="width: 168px">Quick Start</a>
  ·
  <a href="https://discord.gg/wKarAjHm2G" style="width: 168px">Discord</a>
</p>

</div>

## Getting Started

- [English](https://docs.modsharp.net/docs/en-us/guides/getting-started.html)
- [简体中文](https://docs.modsharp.net/docs/zh-cn/guides/getting-started.html)

## Documentation

- [ModSharp](https://docs.modsharp.net/)

## SafetyHook

`Engine/vendors/safetyhook` vendors [cursey/safetyhook at `4abaee2`](https://github.com/cursey/safetyhook/tree/4abaee2ba396426645c490b7f7de637990e9f00a).
Run `python amalgamate.py --polyfill` in that checkout to regenerate `safetyhook.cpp`
and `safetyhook.hpp` for C++20 with ModSharp's existing Zydis and `tl::expected`.

## Community

- [Discord](https://discord.gg/wKarAjHm2G)

## Authors

- [Kxnrl](https://github.com/Kxnrl)
- [BoneTM](https://github.com/BoneTM)
- [laper32](https://github.com/laper32)
- [Nukoooo](https://github.com/Nukoooo)

## License

ModSharp is licensed under the AGPL-3.0 License,  
Special exceptions are outlined in the [LICENSE](./LICENSE) file.
