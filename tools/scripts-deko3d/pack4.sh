cd /mnt/c/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch
P=private/deko3d-poc
rm -rf $P/pack
python3 scripts/deko3d_shaders.py $P/census-1.glsl $P/pack $P/census-2.glsl $P/census-3.glsl $P/dump $P/missing
mkdir -p $P/pak && cp $P/pack/shaders.pak $P/pak/
