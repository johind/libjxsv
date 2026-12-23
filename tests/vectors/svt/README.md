# SVT-JPEG-XS codestreams

Encoded with [SVT-JPEG-XS](https://github.com/OpenVisualCloud/SVT-JPEG-XS) v0.10.0 from generated
gradients: Y rises from left to right, Cb rises and Cr falls from top to bottom, each over the full
sample range. NL,x is 5, and every other encoder setting keeps its default.

| File | Profile | Picture | NL,y | Bits per pixel |
| --- | --- | --- | --- | --- |
| `main420-nly1.jxs` | Main420.12 | 128x64, 4:2:0, 12 bit | 1 | 4 |
| `high420-nly2.jxs` | High420.12 | 128x64, 4:2:0, 12 bit | 2 | 4 |
| `main422-nly0.jxs` | Main422.10 | 128x64, 4:2:2, 10 bit | 0 | 4 |
| `main422-nly1.jxs` | Main422.10 | 128x64, 4:2:2, 10 bit | 1 | 4 |
| `main444-nly1.jxs` | Main444.12 | 128x64, 4:4:4, 8 bit | 1 | 4 |
| `main422-320x180-picture-segment.bin` | Main422.10 | 320x180, 4:2:2, 10 bit | 1 | 2 |

The last file is a whole picture segment: the 14,400-byte codestream behind 60 bytes of boxes from
`jxsv_picture_segment_build` (6 Mbit/s, 50 fps, progressive, time code 00:00:00:01, BT.709, narrow
range).
