# Attribution

This driver is a garnet (SM7435-AB, FT3683G) port of
`https://github.com/qaz6750/FT3658-Touch` (qaz6750, commit
`b02d5da09d2846932bba24fc1fc45b7f753849d1`), itself forked from
`theR4K/SynapticsTouch` <- `gus33000/FocalTechTouch`, ultimately derived
from Microsoft's sample RMI4 HID minidriver (Dealpoint ID #843729).

License: MIT. See `LICENSE` (copied unchanged from the donor repo).
Original copyright holders, preserved in file headers throughout this
tree: Microsoft Corporation, Bingxing Wang, LumiaWoA authors, Roman
Masanin, qaz6750.

Register-map and SPI v2 framing facts for the FT3683G variant (chip ID,
8-byte contact record, protocol nibble) were cross-checked against the
public, independently-authored Linux driver
`https://raw.githubusercontent.com/garnet-linux/linux/6732aa834d54f86d24f38734a3e54ba1d88be50f/drivers/input/touchscreen/focaltech_ft3683g.c`
(GPL-2.0-only, Alexander Koskovich). That file was read for reference
only — no GPL code was copied; the KMDF logic here is a fresh implementation in the
style of the existing MIT `spb.c`/`ftinternal.c`.
