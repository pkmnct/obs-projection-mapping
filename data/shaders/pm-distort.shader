// Wobble and colour-split for the VJ Mixer's channel Distort control
// (obs-shaderfilter). "threshold" is the amount, 0 = off.

uniform float threshold<
    string label = "Amount";
    string widget_type = "slider";
    float minimum = 0.0;
    float maximum = 1.0;
    float step = 0.01;
> = 0.0;

uniform float Alpha_Percentage<
    string label = "Opacity (%)";
    string widget_type = "slider";
    float minimum = 0.0;
    float maximum = 100.0;
    float step = 1.0;
> = 100.0;

float4 mainImage(VertData v_in) : TARGET
{
	float t = elapsed_time;
	float2 uv = v_in.uv;
	// Horizontal wobble that rolls down the picture.
	float wobble = sin(uv.y * 40.0 + t * 6.0) * 0.02 * threshold;
	// Occasional hard tear.
	float tear = step(0.985, frac(sin(floor(uv.y * 30.0) + floor(t * 8.0)) * 43758.5453)) * 0.08 * threshold;
	float2 shifted = float2(frac(uv.x + wobble + tear), uv.y);
	// Split red and blue apart.
	float split = 0.012 * threshold;
	float4 c = image.Sample(textureSampler, shifted);
	c.r = image.Sample(textureSampler, float2(frac(shifted.x + split), shifted.y)).r;
	c.b = image.Sample(textureSampler, float2(frac(shifted.x - split), shifted.y)).b;
	c.a *= Alpha_Percentage * 0.01;
	return c;
}
