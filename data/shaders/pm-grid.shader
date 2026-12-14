// Repeat grid for the VJ Mixer's channel Grid control (obs-shaderfilter).
// Tiles the picture gridWidth x gridHeight times.

uniform int gridWidth<
    string label = "Tiles across";
    string widget_type = "slider";
    int minimum = 1;
    int maximum = 16;
    int step = 1;
> = 2;

uniform int gridHeight<
    string label = "Tiles down";
    string widget_type = "slider";
    int minimum = 1;
    int maximum = 16;
    int step = 1;
> = 2;

float4 mainImage(VertData v_in) : TARGET
{
	float2 tiles = float2(max(gridWidth, 1), max(gridHeight, 1));
	float2 uv = frac(v_in.uv * tiles);
	return image.Sample(textureSampler, uv);
}
