# Installation

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](../../SECURITY.md).

## Before you start

- **Everything on the miner's internal flash is replaced**, including settings. Write down your pool and network settings.
- **Keep a way back.** Have a second SD card with an image that you know works on your miner. For the factory firmware, get the manufacturer's SD image before you start. This project cannot give it to you.
- Check the download against `checksums.txt`. In PowerShell: `Get-FileHash G1M-1.2.1.img.gz`.
- Do not cut the power while flashing.

Connect the miner only to a separate network that computers you trust can reach. Read the [security notice](../../SECURITY.md) first.

## Flashing

1. Write the release image to an SD card.
2. Power the miner off.
3. Insert the SD card.
4. Boot and allow the stock update path to write the image into SPI-NOR.
5. Remove the SD card after flashing completes.
6. Reboot the miner from internal flash.

## First Boot

The public image defaults to:

- network mode: `DHCP`
- login: `admin` / `admin`
- pool account: none in 1.2.1 and 1.2.2-beta.1. **1.2.0 comes with an account that is not yours.** [Check your pool account](../../SECURITY.md#check-pool)
- default profile: safe

Find the miner from your router or DHCP lease table, then open the dashboard in a browser.

## First Session Checklist

1. Open the dashboard and confirm live stats are updating.
2. Open the Admin page and log in with `admin` / `admin`.
3. Change the password. This changes only the web password and **does not secure the miner**. Changing the `root` password as well does not either. [Keep the miner isolated](../../SECURITY.md).
4. Enter your own pool account/worker identity and save the pool settings. Read them again after saving.
5. Confirm the miner is running on the safe profile.
6. Confirm that accepted shares increase, and that this miner and your payout address show up in **your own** pool dashboard.

## Optional Hardware-Dependent Checks

If your unit uses optional mods or supported extra telemetry paths:

- confirm PMBus input power updates if the bridge path is available
- confirm debug UART readback updates if the mod is installed and enabled

Neither path should be required for the miner to boot and mine.

## Upgrade and downgrade

Both use the same steps as a first installation, with the image you want.

| From | To | Notes |
|---|---|---|
| Factory | 1.2.1 | Not recommended until a corrected release is available |
| 1.2.1 | 1.2.2-beta.1 | Only if 1.2.1 gets no mining replies. Flashing this image has not been tested on hardware |
| 1.2.2-beta.1 | 1.2.1 | Same steps. Not tested on hardware |
| Any | Factory | Use the manufacturer's SD image |
| Any | `main` | There is no image. Do not copy single files from `main` onto a miner |

Installing 1.2.0, 1.2.1 or 1.2.2-beta.1 again brings back the default accounts, the developer key and the diagnostic function. Moving between these versions does not fix them.

Settings are not known to survive a change of version. Expect to enter them again.
