"""A photo with a GPS position and rotation, for the upload test."""
import sys
from PIL import Image, ImageDraw
im = Image.new("RGB", (3000, 2000), (70, 130, 200))
d = ImageDraw.Draw(im)
d.polygon([(200, 1900), (1500, 300), (2800, 1900)], fill=(90, 90, 110))
ex = Image.Exif()
ex[0x0112] = 6
gps = ex.get_ifd(0x8825)
gps[1], gps[2], gps[3], gps[4] = "N", (51.0, 19.0, 0.0), "E", (9.0, 30.0, 0.0)
im.save(sys.argv[1], quality=92, exif=ex)
