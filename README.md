# AcQcomUsbPhy

Qualcomm USB2 HS and QMP USB3/USB43DP PHY kernel extension for [A64Core](https://github.com/A64Core/A64CorePkg).

> [!WARNING]
> `AcQcomUsbPhy` is in early alpha development and is not yet finalized.

## Build

Requires macOS with Xcode / Command Line Tools and `make`.

```bash
make            # Build build/AcQcomUsbPhy.kext
make fmt-check  # Check code formatting
make clean      # Remove build/
```

## Credits

- [Linux](https://github.com/torvalds/linux) -- Qualcomm QMP and Synopsys HS USB PHY init tables and sequences (`drivers/phy/qualcomm/`, `drivers/clk/qcom/gcc-sc8280xp.c`, `GPL-2.0-only`).

## License

GNU General Public License v2.0 only (`GPL-2.0-only`). See [LICENSE](LICENSE).
