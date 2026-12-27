// GeneralsX @build dhaap 26/12/2026 d3dprobe: does the d3d8.dll next to this program support the modern graphics?
// Checks, in order: device creation, the GeneralsX D3D9 bridge, an R16G16B16A16F render target, and that every *.cso file
// given on the command line (D3D9 SM3 bytecode) is accepted. Prints one line per check; exit code = number of failures.
#include <windows.h>
#include <d3d8.h>
#include <stdio.h>
#include <vector>

static const GUID kGXD3D9Access = { 0x47584439, 0x0001, 0x4e41, { 0x8b, 0x10, 0x53, 0x41, 0x47, 0x45, 0x44, 0x39 } };	// d3d9bridge.cpp

static int s_failed = 0;
static void check(const char *what, bool ok, long hr = 0)
{
	printf("%-28s %s (0x%08lx)\n", what, ok ? "ok" : "FAILED", (unsigned long)hr);
	fflush(stdout);
	s_failed += ok ? 0 : 1;
}

int main(int argc, char **argv)
{
	HMODULE lib = LoadLibraryA("d3d8.dll");
	check("load d3d8.dll", lib != nullptr, (long)GetLastError());
	if (!lib)
		return 1;
	char path[MAX_PATH] = "";
	GetModuleFileNameA(lib, path, sizeof(path));
	printf("  %s\n", path);
	typedef IDirect3D8 *(WINAPI *Create)(UINT);
	Create create = (Create)(void *)GetProcAddress(lib, "Direct3DCreate8");
	IDirect3D8 *d3d = create ? create(D3D_SDK_VERSION) : nullptr;
	check("Direct3DCreate8", d3d != nullptr);
	if (!d3d)
		return s_failed;
	D3DADAPTER_IDENTIFIER8 id = {};
	d3d->GetAdapterIdentifier(0, 0, &id);
	printf("  adapter: %s\n", id.Description);
	HWND hwnd = CreateWindowA("STATIC", "d3dprobe", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, nullptr, nullptr, nullptr, nullptr);
	D3DPRESENT_PARAMETERS pp = {};
	pp.Windowed = TRUE;
	pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
	pp.BackBufferFormat = D3DFMT_X8R8G8B8;
	pp.BackBufferWidth = 640;
	pp.BackBufferHeight = 480;
	pp.EnableAutoDepthStencil = TRUE;
	pp.AutoDepthStencilFormat = D3DFMT_D24S8;
	IDirect3DDevice8 *dev = nullptr;
	HRESULT hr = d3d->CreateDevice(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
	check("CreateDevice", SUCCEEDED(hr) && dev, hr);
	if (!dev)
		return s_failed;
	IUnknown *dev9 = nullptr;
	hr = dev->QueryInterface(kGXD3D9Access, (void **)&dev9);
	check("GeneralsX D3D9 bridge", SUCCEEDED(hr) && dev9, hr);
	IDirect3DTexture8 *rt = nullptr;
	hr = dev->CreateTexture(256, 256, 1, D3DUSAGE_RENDERTARGET, (D3DFORMAT)113 /* D3DFMT_A16B16G16R16F */, D3DPOOL_DEFAULT, &rt);
	check("RGBA16F render target", SUCCEEDED(hr) && rt, hr);
	int good = 0, bad = 0;
	for (int i = 1; i < argc; ++i)
	{
		FILE *f = fopen(argv[i], "rb");
		if (!f)
			continue;
		fseek(f, 0, SEEK_END);
		std::vector<DWORD> code((size_t)ftell(f) / 4);
		fseek(f, 0, SEEK_SET);
		const size_t got = fread(code.data(), 4, code.size(), f);
		fclose(f);
		if (got < 2)
			continue;
		DWORD h = 0;
		const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_END() };
		hr = (code[0] >> 16) == 0xFFFF ? dev->CreatePixelShader(code.data(), &h) : dev->CreateVertexShader(decl, code.data(), &h, 0);
		if (SUCCEEDED(hr) && h)
			++good;
		else
		{
			++bad;
			printf("  shader refused: %s 0x%08lx\n", argv[i], (unsigned long)hr);
		}
	}
	printf("shaders: %d accepted, %d refused\n", good, bad);
	s_failed += bad;
	dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF204060, 1.0f, 0);
	hr = dev->Present(nullptr, nullptr, nullptr, nullptr);
	check("Present", SUCCEEDED(hr), hr);
	printf("%s\n", s_failed ? "RESULT: FAILED" : "RESULT: OK");
	return s_failed;
}
