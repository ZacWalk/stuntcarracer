//
// game_view.cpp — Presentation, HUD/scene rendering, car model geometry and
// drawn UI menu bar construction. Reads simulation state through the read-only
// accessors in game.h and dispatches user commands back to simulation actions.
//

#include "game_view.h"
#include "render.scene.h"

#include "libdesktop/ui/agent.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

using namespace std::string_view_literals;

namespace
{
	std::vector<RoadTexture> g_roadTexture;
	SceneRenderer g_renderer;

	bool g_showStats = false;
	double g_fpsTime = 0.0;
	int g_fpsFrameCount = 0;
	double g_fps = 0.0;
	uint64_t g_syncedTrackRevision = 0;

	// Amiga-style palette for game colors
	constexpr int NUM_PALETTE_ENTRIES = 42;

	constexpr PaletteColor SCPalette[NUM_PALETTE_ENTRIES] = {
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},
		{0x00, 0x00, 0x00},

		// car colours 1
		{0x00, 0x00, 0x00},
		{0x88, 0x00, 0x22},
		{0xaa, 0x00, 0x33},
		{0xcc, 0x00, 0x44},
		{0xee, 0x00, 0x55},
		{0x22, 0x22, 0x33},
		{0x44, 0x44, 0x44},
		{0x33, 0x33, 0x33},

		// car colours 2
		{0x00, 0x00, 0x00},
		{0x22, 0x00, 0x88},
		{0x33, 0x00, 0xaa},
		{0x44, 0x00, 0xcc},
		{0x55, 0x00, 0xee},
		{0x22, 0x22, 0x33},
		{0x44, 0x44, 0x44},
		{0x33, 0x33, 0x33},

		// track colours (i.e. Stunt Car Racer car colours)
		{0x00, 0x00, 0x00},
		{0x99, 0x99, 0x77},
		{0xbb, 0xbb, 0x99},
		{0xff, 0xff, 0x00},
		{0x99, 0xbb, 0x33},
		{0x55, 0x77, 0x77},
		{0x55, 0xbb, 0xff},
		{0x55, 0x99, 0xff},
		{0x33, 0x55, 0x77},
		{0x55, 0x00, 0x00},
		{0x77, 0x33, 0x33},
		{0x99, 0x55, 0x55},
		{0xdd, 0x99, 0x99},
		{0x77, 0x77, 0x55},
		{0xbb, 0xbb, 0xbb},
		{0xff, 0xff, 0xff},
	};

	// The 8x8 font is drawn a whole multiple of its size, one more for each TEXT_SCALE_HEIGHT pixels of height to the
	// nearest, so the text keeps its size against the picture as the window grows and stays crisp.
	constexpr int TEXT_SCALE_HEIGHT = 400;

	constexpr int32_t MAX_VERTICES_PER_CAR = 142 * 3;
	SceneVertex* pCarVertices = nullptr;
	int32_t numCarVertices = 0;

	// The car's model, as CreateCarInVB lays it out: four wheels, then the body, then the cockpit on it. Each is
	// convex, so each is drawn as a part of its own.
	constexpr int kWheelTriangles = 24;
	constexpr int kWheelVertices = kWheelTriangles * 3;
	constexpr int kBodyTriangles = 12;

	void StoreCarTriangle(const COORD_3D* c1, const COORD_3D* c2, const COORD_3D* c3, SceneVertex* pVertices,
	                      const uint32_t colour)
	{
		if (numCarVertices + 3 > MAX_VERTICES_PER_CAR)
		{
			ShowError(L"Exceeded numCarVertices", L"StoreCarTriangle");
			return;
		}

		const Vec3 v1(c1->x, c1->y, c1->z);
		const Vec3 v2(c2->x, c2->y, c2->z);
		const Vec3 v3(c3->x, c3->y, c3->z);

		pVertices[numCarVertices].pos = v1;
		pVertices[numCarVertices].color = colour;
		pVertices[numCarVertices].tu = 0;
		pVertices[numCarVertices].tv = 0;
		++numCarVertices;

		pVertices[numCarVertices].pos = v2;
		pVertices[numCarVertices].color = colour;
		pVertices[numCarVertices].tu = 0;
		pVertices[numCarVertices].tv = 0;
		++numCarVertices;

		pVertices[numCarVertices].pos = v3;
		pVertices[numCarVertices].color = colour;
		pVertices[numCarVertices].tu = 0;
		pVertices[numCarVertices].tv = 0;
		++numCarVertices;
	}

	void StoreCarQuad(const COORD_3D& c0, const COORD_3D& c1, const COORD_3D& c2, const COORD_3D& c3,
	                  SceneVertex* pVertices, const uint32_t colour)
	{
		StoreCarTriangle(&c0, &c1, &c2, pVertices, colour);
		StoreCarTriangle(&c0, &c2, &c3, pVertices, colour);
	}

	void StoreWheel(const double x0, const double x1, const double z, SceneVertex* pVertices, const bool hubAtX0)
	{
		constexpr int sides = 6;
		constexpr double centreY = -VCAR_HEIGHT / 8.0;
		constexpr double sqrtThree = 1.7320508075688772;
		constexpr double verticalRadius = VCAR_HEIGHT / (4.0 * sqrtThree);
		constexpr double longitudinalRadius = 24.0;
		const uint32_t tire = SCRGB(SCR_BASE_COLOUR + 0);
		COORD_3D inner[sides];
		COORD_3D outer[sides];
		for (int side = 0; side < sides; ++side)
		{
			const double angle = side * 2.0 * PI / sides;
			const double y = centreY + std::sin(angle) * verticalRadius;
			const double wheelZ = z + std::cos(angle) * longitudinalRadius;
			inner[side] = {x0, y, wheelZ};
			outer[side] = {x1, y, wheelZ};
		}
		for (int side = 0; side < sides; ++side)
		{
			const int next = (side + 1) % sides;
			StoreCarQuad(inner[side], inner[next], outer[next], outer[side], pVertices, tire);
		}
		for (int side = 1; side < sides - 1; ++side)
		{
			StoreCarTriangle(&inner[0], &inner[side + 1], &inner[side], pVertices, tire);
			StoreCarTriangle(&outer[0], &outer[side], &outer[side + 1], pVertices, tire);
		}

		// A smaller hex on the outward face reads as a hub at low resolution.
		const double hubX = hubAtX0 ? x0 - 0.5 : x1 + 0.5;
		const uint32_t hub = SCRGB(SCR_BASE_COLOUR + 7);
		COORD_3D hubVertices[sides];
		for (int side = 0; side < sides; ++side)
		{
			const double angle = side * 2.0 * PI / sides;
			hubVertices[side] = {
				hubX,
				centreY + std::sin(angle) * verticalRadius * 0.48,
				z + std::cos(angle) * longitudinalRadius * 0.48,
			};
		}
		for (int side = 1; side < sides - 1; ++side)
		{
			if (hubAtX0) StoreCarTriangle(&hubVertices[0], &hubVertices[side + 1], &hubVertices[side], pVertices, hub);
			else StoreCarTriangle(&hubVertices[0], &hubVertices[side], &hubVertices[side + 1], pVertices, hub);
		}
	}

	void CreateCarInVB(SceneVertex* pVertices)
	{
		// car co-ordinates
		static COORD_3D car[16 + 8] = {
			// x,				y,					z
			{-VCAR_WIDTH / 2, -VCAR_HEIGHT / 4, -VCAR_LENGTH / 2}, // rear left wheel
			{-VCAR_WIDTH / 2, 0, -VCAR_LENGTH / 2},
			{-VCAR_WIDTH / 4, 0, -VCAR_LENGTH / 2},
			{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},

			{VCAR_WIDTH / 4, -VCAR_HEIGHT / 4, -VCAR_LENGTH / 2}, // rear right wheel
			{VCAR_WIDTH / 4, 0, -VCAR_LENGTH / 2},
			{VCAR_WIDTH / 2, 0, -VCAR_LENGTH / 2},
			{VCAR_WIDTH / 2, -VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},

			{-VCAR_WIDTH / 2, -VCAR_HEIGHT / 4, VCAR_LENGTH / 2}, // front left wheel
			{-VCAR_WIDTH / 2, 0, VCAR_LENGTH / 2},
			{-VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
			{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 4, VCAR_LENGTH / 2},

			{VCAR_WIDTH / 4, -VCAR_HEIGHT / 4, VCAR_LENGTH / 2}, // front right wheel
			{VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
			{VCAR_WIDTH / 2, 0, VCAR_LENGTH / 2},
			{VCAR_WIDTH / 2, -VCAR_HEIGHT / 4, VCAR_LENGTH / 2},

			{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, -VCAR_LENGTH / 2}, // car rear points
			{-(3 * VCAR_WIDTH) / 16, VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},
			{3 * VCAR_WIDTH / 16, VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},
			{VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, -VCAR_LENGTH / 2},

			{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, VCAR_LENGTH / 2}, // car front points
			{-VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
			{VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
			{VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, VCAR_LENGTH / 2},
		};

		// rear left wheel
		StoreWheel(-VCAR_WIDTH / 2.0, -VCAR_WIDTH / 4.0, -VCAR_LENGTH / 2.0, pVertices, true);
		StoreWheel(VCAR_WIDTH / 4.0, VCAR_WIDTH / 2.0, -VCAR_LENGTH / 2.0, pVertices, false);
		StoreWheel(-VCAR_WIDTH / 2.0, -VCAR_WIDTH / 4.0, VCAR_LENGTH / 2.0, pVertices, true);
		StoreWheel(VCAR_WIDTH / 4.0, VCAR_WIDTH / 2.0, VCAR_LENGTH / 2.0, pVertices, false);

		// car left side
		uint32_t colour = SCRGB(SCR_BASE_COLOUR + 12);
		StoreCarTriangle(&car[4 + 16], &car[5 + 16], &car[1 + 16], pVertices, colour);
		StoreCarTriangle(&car[4 + 16], &car[1 + 16], &car[0 + 16], pVertices, colour);
		// car right side
		StoreCarTriangle(&car[3 + 16], &car[2 + 16], &car[6 + 16], pVertices, colour);
		StoreCarTriangle(&car[3 + 16], &car[6 + 16], &car[7 + 16], pVertices, colour);

		// car back
		colour = SCRGB(SCR_BASE_COLOUR + 10);
		StoreCarTriangle(&car[0 + 16], &car[1 + 16], &car[2 + 16], pVertices, colour);
		StoreCarTriangle(&car[0 + 16], &car[2 + 16], &car[3 + 16], pVertices, colour);
		// car front
		StoreCarTriangle(&car[7 + 16], &car[6 + 16], &car[5 + 16], pVertices, colour);
		StoreCarTriangle(&car[7 + 16], &car[5 + 16], &car[4 + 16], pVertices, colour);

		// car top
		colour = SCRGB(SCR_BASE_COLOUR + 15);
		StoreCarTriangle(&car[1 + 16], &car[5 + 16], &car[6 + 16], pVertices, colour);
		StoreCarTriangle(&car[1 + 16], &car[6 + 16], &car[2 + 16], pVertices, colour);
		// car bottom
		colour = SCRGB(SCR_BASE_COLOUR + 9);
		StoreCarTriangle(&car[3 + 16], &car[7 + 16], &car[4 + 16], pVertices, colour);
		StoreCarTriangle(&car[3 + 16], &car[4 + 16], &car[0 + 16], pVertices, colour);

		// Raised cockpit: a compact contrasting cabin breaks up the original wedge.
		const COORD_3D cockpit[8] = {{-24, 30, -42}, {24, 30, -42}, {-24, 30, 48}, {24, 30, 48},
		                             {-15, 64, -24}, {15, 64, -24}, {-15, 58, 30}, {15, 58, 30}};
		colour = SCRGB(SCR_BASE_COLOUR + 6);
		StoreCarQuad(cockpit[0], cockpit[4], cockpit[6], cockpit[2], pVertices, colour);
		StoreCarQuad(cockpit[1], cockpit[3], cockpit[7], cockpit[5], pVertices, colour);
		StoreCarQuad(cockpit[0], cockpit[1], cockpit[5], cockpit[4], pVertices, colour);
		StoreCarQuad(cockpit[2], cockpit[6], cockpit[7], cockpit[3], pVertices, colour);
		colour = SCRGB(SCR_BASE_COLOUR + 15);
		StoreCarQuad(cockpit[4], cockpit[5], cockpit[7], cockpit[6], pVertices, colour);
	}

	void DrawCarBody(SceneRenderer& r)
	{
		const int bodyFirstVertex = 4 * kWheelVertices;
		const int cockpitFirstVertex = bodyFirstVertex + kBodyTriangles * 3;
		r.DrawConvexPart(pCarVertices, bodyFirstVertex, kBodyTriangles);
		r.DrawConvexPart(pCarVertices, cockpitFirstVertex, (numCarVertices - cockpitFirstVertex) / 3);
	}

	Mat4 BuildViewMatrix(const GameViewState& view, const GameModeType mode)
	{
		if (mode == TRACK_MENU || mode == TRACK_PREVIEW)
		{
			// viewpoint* and target* are render-space world units; LookAt uses +Y up while
			// world coordinates store higher altitudes as more-negative Y.
			const Vec3 vUpVec(0.0, 1.0, 0.0);
			const Vec3 vEyePt(view.viewpointX, -view.viewpointY, view.viewpointZ);
			const Vec3 vLookatPt(view.targetX, -view.targetY, view.targetZ);
			return Mat4LookAtLH(vEyePt, vLookatPt, vUpVec);
		}

		// Build view matrix manually: translate then rotate.
		const Mat4 matTrans = Mat4Translation(-view.viewpointX, view.viewpointY, -view.viewpointZ);
		Mat4 matRot = Mat4::Identity();
		Mat4 matTemp = Mat4RotationY(-view.viewpointYAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationX(-view.viewpointXAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationZ(-view.viewpointZAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		return Mat4Multiply(matTrans, matRot);
	}

	Mat4 BuildOpponentCarTransform(const GameViewState& view)
	{
		Mat4 matRot = Mat4::Identity();
		Mat4 matTemp = Mat4RotationZ(view.opponentZAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationX(view.opponentXAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationY(view.opponentYAngle);
		matRot = Mat4Multiply(matRot, matTemp);
		const Mat4 matTrans = Mat4Translation(view.opponentX, -view.opponentY + VCAR_HEIGHT / 4, view.opponentZ);
		return Mat4Multiply(matRot, matTrans);
	}

	void BuildPlayerCarTransforms(const GameViewState& view, Mat4& matWorldCar, Mat4 (&matWorldCarWheels)[4])
	{
		// Use render angles (road-aligned when grounded) so the car visibly sits
		// flush with the track in outside view. Yaw still comes from physics.
		Mat4 matRot = Mat4::Identity();
		const double xa = AngleToRadians(view.renderXAngle);
		const double ya = AngleToRadians(view.playerYawAngle);
		const double za = AngleToRadians(view.renderZAngle);
		Mat4 matTemp = Mat4RotationZ(za);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationX(xa);
		matRot = Mat4Multiply(matRot, matTemp);
		matTemp = Mat4RotationY(ya);
		matRot = Mat4Multiply(matRot, matTemp);
		const Mat4 matTrans = Mat4Translation(view.playerX, view.renderCarY, view.playerZ);
		matWorldCar = Mat4Multiply(matRot, matTrans);
		for (int wheel = 0; wheel < 4; ++wheel)
		{
			const Mat4 suspension = Mat4Translation(0.0, view.renderWheelY[wheel], 0.0);
			matWorldCarWheels[wheel] = Mat4Multiply(suspension, matWorldCar);
		}
	}

	void DrawPlayerCar(SceneRenderer& r, const GameViewState& view)
	{
		if (!pCarVertices || numCarVertices < 3) return;

		Mat4 matWorldCar;
		Mat4 matWorldCarWheels[4];
		BuildPlayerCarTransforms(view, matWorldCar, matWorldCarWheels);

		r.BeginGroup(Placement::Nearest);

		for (int wheel = 0; wheel < 4; ++wheel)
		{
			r.SetWorldMatrix(matWorldCarWheels[wheel]);
			r.DrawConvexPart(pCarVertices, wheel * kWheelVertices, kWheelTriangles);
		}

		r.SetWorldMatrix(matWorldCar);
		DrawCarBody(r);

		r.EndGroup();
	}

	void RenderText(const double fTime, const TrackState& track, const GameState& game, const GameViewState& view,
	                const GameModeType GameMode)
	{
		const int screenW = g_renderer.GetWidth();
		const int screenH = g_renderer.GetHeight();
		const int scale = std::max(1, static_cast<int>(std::lround(static_cast<double>(screenH) / TEXT_SCALE_HEIGHT)));
		constexpr uint32_t textColor = XRGB(255, 255, 0);
		const int textWidth = 8 * scale;
		const int textHeight = 8 * scale;
		const int hudPadding = 8 * scale;
		const int hudRowHeight = 14 * scale;

		auto drawText = [&](const int x, const int y, const std::wstring_view text, const uint32_t color)
		{
			g_renderer.DrawGameText(x, y, text, color, scale);
		};

		auto drawTextRightAligned =
			[&](const int right, const int y, const std::wstring_view text, const uint32_t color)
		{
			drawText(right - static_cast<int>(text.size()) * textWidth, y, text, color);
		};

		auto drawTextCentered = [&](const int y, const std::wstring_view text, const uint32_t color)
		{
			const int width = static_cast<int>(text.size()) * textWidth;
			drawText((screenW - width) / 2, y, text, color);
		};

		auto drawTitle = [&](const std::wstring_view text, const uint32_t color)
		{
			g_renderer.DrawTextLargeCentered(10 * scale, text, color, 2 * scale);
		};

		// What the keys do on a screen with no HUD, on the HUD's band: the first of the hints that fits the width.
		auto drawHint = [&](const std::initializer_list<std::wstring_view> hints)
		{
			for (const auto hint : hints)
			{
				if (static_cast<int>(hint.size()) * textWidth > screenW - hudPadding * 2) continue;
				const int top = screenH - hudPadding * 2 - textHeight;
				g_renderer.BlendRect(0, top, screenW - 1, screenH - 1, XRGB(0, 0, 0), 128);
				drawTextCentered(top + hudPadding, hint, textColor);
				return;
			}
		};

		if (g_showStats)
		{
			drawText(hudPadding, 4 * scale, L"Version 1.0", textColor);
			drawTextRightAligned(screenW - hudPadding, 4 * scale, format(L"FPS: %.1f", g_fps), textColor);
		}

		switch (GameMode)
		{
		case TRACK_MENU:
			drawTitle(track.TrackID != NO_TRACK ? GetTrackName(track.TrackID) : L"Select a Track", textColor);
			drawHint({L"1-8 or Left/Right: track   Up/Down: scenery   S: preview", L"1-8: track   S: preview"});
			break;

		case TRACK_PREVIEW:
			drawTitle(GetTrackName(track.TrackID), textColor);
			if (!view.paused) drawHint({L"S: start the race   Esc: track menu", L"S: start   Esc: menu"});
			break;

		case GAME_IN_PROGRESS:
		case GAME_OVER:
		{
			wchar_t lapText[3] = L"  ";
			std::wstring_view title;
			uint32_t titleColor = textColor;

			// Output opponent's name for four seconds at race start
			if (fTime - view.gameStartTime < 4.0 && game.opponentsID != NO_OPPONENT)
			{
				title = GetOpponentName(game.opponentsID);
			}
			if (game.lapNumber[PLAYER] > 0) std::swprintf(lapText, std::size(lapText), L"%d", game.lapNumber[PLAYER]);

			const bool compactHud = screenW < 480 * scale;
			const auto lapBoost = compactHud ? format(L"Lap %ls  Boost %d", lapText, game.boostReserve)
			                                 : format(L"Lap: %ls   Boost: %d", lapText, game.boostReserve);
			const auto opponentDistance = compactHud
			                                  ? format(L"Opp. distance %d", CalculateOpponentsDistance(game))
			                                  : format(L"Opponent Distance: %d", CalculateOpponentsDistance(game));
			const auto speed = format(compactHud ? L"Speed %d" : L"Speed: %d", CalculateDisplaySpeed(game));
			const auto damage = format(compactHud ? L"Damage %d" : L"Damage: %d", game.new_damage);

			const int hudRows = compactHud ? 4 : 2;
			const int hudHeight = hudPadding * 2 + hudRows * hudRowHeight - (hudRowHeight - textHeight);
			const int hudTop = screenH - hudHeight;
			g_renderer.BlendRect(0, hudTop, screenW - 1, screenH - 1, XRGB(0, 0, 0), 128);

			if (compactHud)
			{
				drawText(hudPadding, hudTop + hudPadding, lapBoost, textColor);
				drawText(hudPadding, hudTop + hudPadding + hudRowHeight, opponentDistance, textColor);
				drawText(hudPadding, hudTop + hudPadding + hudRowHeight * 2, speed, textColor);
				drawText(hudPadding, hudTop + hudPadding + hudRowHeight * 3, damage, textColor);
			}
			else
			{
				drawText(hudPadding, hudTop + hudPadding, lapBoost, textColor);
				drawTextRightAligned(screenW - hudPadding, hudTop + hudPadding, speed, textColor);
				drawText(hudPadding, hudTop + hudPadding + hudRowHeight, opponentDistance, textColor);
				drawTextRightAligned(screenW - hudPadding, hudTop + hudPadding + hudRowHeight, damage, textColor);
			}

			if (game.raceFinished)
			{
				const double finishTime = view.gameEndTime > 0.0 ? view.gameEndTime : fTime;
				const double diffTime = std::max(0.0, fTime - finishTime);

				if (GameMode == GAME_OVER)
				{
					title = L"GAME OVER";
					drawTextCentered(30 * scale,
					                 screenW >= 360 * scale ? L"Use Game menu to return to track menu"
					                                        : L"Use Game menu to return",
					                 textColor);
				}
				else
				{
					const int32_t intTime = static_cast<int32_t>(diffTime);
					if (diffTime - static_cast<double>(intTime) < 0.5) titleColor = XRGB(255, 255, 255);
					else titleColor = XRGB(0, 0, 0);

					title = game.raceWon ? L"RACE WON" : L"RACE LOST";
				}
			}
			if (!title.empty()) drawTitle(title, titleColor);
		}
		break;
		}

		// A paused race or preview says so: otherwise it looks as if the game has hung.
		if (view.paused && (GameMode == TRACK_PREVIEW || GameMode == GAME_IN_PROGRESS))
		{
			const int top = screenH / 2 - textHeight * 3;
			g_renderer.BlendRect(0, top, screenW - 1, top + hudPadding * 2 + textHeight * 4 - 1, XRGB(0, 0, 0), 128);
			g_renderer.DrawTextLargeCentered(top + hudPadding, L"PAUSED", textColor, 2 * scale);
			drawTextCentered(top + hudPadding + textHeight * 3, L"O: resume", textColor);
		}
	}

	ui::command_ptr MakeMenuCommand(const std::string_view text, const std::string_view id,
	                                std::function<void()> invoke = {}, const bool enable = true,
	                                const bool checked = false, const platform::key accelerator = platform::key::none,
	                                const std::string_view displayed_accelerator = {})
	{
		auto command = std::make_shared<ui::command>();
		command->id = id;
		command->text = text;
		// Set only for a key the menu does not run, Start Race's S: the menu shows accelerators itself.
		command->accelerator_text = displayed_accelerator;
		if (accelerator != platform::key::none) command->accelerators.push_back({accelerator, 0});
		command->invoke = std::move(invoke);
		command->enable = enable;
		command->checked = checked;
		command->checkable = checked;
		return command;
	}

	ui::command_ptr MakeMenuSeparator()
	{
		// The drawn menu draws a null entry as a separator.
		return nullptr;
	}

	// Built apart from AppInit so the self-tests can check it without a window. The menu
	// callbacks are rebuilt when a submenu opens, so enable and checked state never goes stale.
	std::vector<ui::command_ptr> BuildGameMenuItems()
	{
		const GameViewState state = GetGameViewState();
		const TrackState& trackState = GetTrackState();
		const auto isMenu = state.mode == TRACK_MENU;
		const auto isPreview = state.mode == TRACK_PREVIEW;
		const auto isGame = state.mode == GAME_IN_PROGRESS;
		const auto isOver = state.mode == GAME_OVER;
		const auto hasTrack = trackState.TrackID != NO_TRACK;

		// --- Game menu ---
		std::vector<ui::command_ptr> game;
		// Start Race keeps a written hint and no accelerator: S is read by
		// AppHandleKeyDown, and in a race it toggles the camera.
		game.push_back(MakeMenuCommand("&Start Race", IDM_START_RACE, [] { GameStartOrPreview(); },
		                               (isMenu && hasTrack) || isPreview, false, platform::key::none, "S"));
		// A restart is a new race on the same track: lap count, boost and the
		// finish banner go back to their starting values along with the cars.
		game.push_back(MakeMenuCommand("&Restart Race", IDM_RESTART_RACE, [] { GameRestartRace(); }, isGame || isOver,
		                               false, platform::key::z));
		game.push_back(MakeMenuCommand("Back to Track &Menu", IDM_BACK_TO_MENU, [] { GameBackToMenu(); }, !isMenu,
		                               false, platform::key::escape));
		game.push_back(MakeMenuSeparator());
		game.push_back(MakeMenuCommand("&Pause", IDM_PAUSE, [] { GameSetPaused(true); },
		                               (isGame || isPreview) && !state.paused, false, platform::key::p));
		game.push_back(MakeMenuCommand("R&esume", IDM_RESUME, [] { GameSetPaused(false); }, state.paused, false,
		                               platform::key::o));
		game.push_back(MakeMenuSeparator());
		game.push_back(MakeMenuCommand("Re&verse Car", IDM_REVERSE_CAR, [] { GameReverseCar(); }, isGame, false,
		                               platform::key::r));
		game.push_back(MakeMenuSeparator());
		game.push_back(MakeMenuCommand("E&xit", IDM_EXIT, [] { GameClose(); }));

		// --- Track menu ---
		std::vector<ui::command_ptr> track;
		for (int i = 0; i < NUM_TRACKS; ++i)
		{
			const auto track_id = i;
			const auto name = core::utf16_to_utf8(std::wstring_view(GetTrackName(i)));
			track.push_back(MakeMenuCommand(ui::escape_mnemonic(name), "track_" + ui::agent_command_name(name),
			                                [track_id]
			{
				if (GetGameViewState().mode == TRACK_MENU)
				{
					if (!GameSelectTrack(track_id)) ShowError(L"Failed to convert track", L"Error");
				}
			}, isMenu, trackState.TrackID == track_id));
		}

		// --- View menu ---
		std::vector<ui::command_ptr> view;
		// Space toggles the camera through AppHandleKeyDown, as S starts a race: shown, not bound.
		const auto space = platform::format_keyboard_accelerator({{platform::key::space, 0}});
		view.push_back(MakeMenuCommand("&Outside Camera", IDM_OUTSIDE_VIEW, [] { GameToggleOutsideView(); }, isGame,
		                               state.outsideView, platform::key::none, space));
		view.push_back(MakeMenuCommand("Show S&tats", IDM_SHOW_STATS, [] { g_showStats = !g_showStats; }, true,
		                               g_showStats, platform::key::f5));
		view.push_back(MakeMenuSeparator());
		static constexpr std::string_view scenery_names[] = {"Scenery &1"sv, "Scenery &2"sv, "Scenery &3"sv,
		                                                     "Scenery &4"sv, "Scenery &5"sv};
		for (int i = 0; i < 5; ++i)
		{
			const auto scenery = i;
			view.push_back(MakeMenuCommand(scenery_names[i], "view_scenery_" + std::to_string(i + 1),
			                               [scenery] { SetSceneryType(scenery); }, true, GetSceneryType() == scenery));
		}

		// --- Speed menu ---
		std::vector<ui::command_ptr> speed;
		speed.push_back(MakeMenuCommand("&Increase Speed", IDM_SPEED_INCREASE, [] { GameIncreaseSpeed(); },
		                                state.frameGap > 1, false, platform::key::f9));
		speed.push_back(MakeMenuCommand("&Decrease Speed", IDM_SPEED_DECREASE, [] { GameDecreaseSpeed(); }, true, false,
		                                platform::key::f10));

		// --- Debug menu ---
		std::vector<ui::command_ptr> debug;
		debug.push_back(MakeMenuCommand("Pause &Player", IDM_PAUSE_PLAYER, [] { GameTogglePausePlayer(); }, true,
		                                state.playerPaused, platform::key::f6));
		debug.push_back(MakeMenuCommand("Pause &Opponent", IDM_PAUSE_OPPONENT, [] { GameTogglePauseOpponent(); }, true,
		                                state.opponentPaused, platform::key::f7));

		std::vector<ui::command_ptr> menus;
		const auto make_menu = [](const std::string_view text, std::vector<ui::command_ptr> items)
		{
			auto menu = std::make_shared<ui::command>();
			menu->text = text;
			menu->menu = [items = std::move(items)]
			{
				return items;
			};
			return menu;
		};
		menus.push_back(make_menu("&Game", std::move(game)));
		menus.push_back(make_menu("&Track", std::move(track)));
		menus.push_back(make_menu("&View", std::move(view)));
		menus.push_back(make_menu("&Speed", std::move(speed)));
		menus.push_back(make_menu("&Debug", std::move(debug)));
		return menus;
	}
} // namespace

ScreenSize GetScreenDimensions(const SceneRenderer& r)
{
	return {r.GetWidth(), r.GetHeight()};
}

std::string GameWindowTitle(const bool sound_available)
{
	return sound_available ? "Stunt Car Racer" : "Stunt Car Racer (no sound)";
}

uint32_t SCRGB(const int32_t colour_index)
{
	return XRGB(SCPalette[colour_index].r, SCPalette[colour_index].g, SCPalette[colour_index].b);
}

void CreateCarVertexBuffer()
{
	if (pCarVertices == nullptr)
	{
		pCarVertices = new SceneVertex[MAX_VERTICES_PER_CAR];
	}

	numCarVertices = 0;
	CreateCarInVB(pCarVertices);
}

void FreeCarVertexBuffer()
{
	delete[] pCarVertices;
	pCarVertices = nullptr;
}

void DrawCar(SceneRenderer& r)
{
	if (!pCarVertices || numCarVertices < 3) return;

	for (int wheel = 0; wheel < 4; ++wheel) r.DrawConvexPart(pCarVertices, wheel * kWheelVertices, kWheelTriangles);

	DrawCarBody(r);
}

void CreateResources()
{
	CreateTrackVertexBuffer(GetTrackState());
	g_syncedTrackRevision = GetGameViewState().trackRevision;
	CreateShadowVertexBuffer();
	CreateCarVertexBuffer();

	// Load road textures from embedded resources. The road takes only their first row.
	static std::string_view roadTexNames[] = {"RoadYellowDark.bmp", "RoadYellowLight.bmp", "RoadRedDark.bmp",
	                                          "RoadRedLight.bmp",   "RoadBlack.bmp",       "RoadWhite.bmp"};
	g_roadTexture.clear();
	g_roadTexture.resize(std::size(roadTexNames));
	for (size_t i = 0; i < std::size(roadTexNames); ++i)
	{
		const auto data = platform::embedded_resource_data(roadTexNames[i]);
		const auto image = data.empty() ? nullptr : platform::load_image_memory(data);
		if (image && image->width() > 0 && image->height() > 0)
		{
			const auto* row = reinterpret_cast<const uint32_t*>(image->pixels_line(0));
			g_roadTexture[i] = RoadTexture::FromRow(row, image->width());
		}
		else
			ShowError(format(L"Failed to load road texture: %ls", core::utf8_to_utf16(roadTexNames[i]).c_str()),
			          L"Warning");
	}

	// Set projection transform
	const double fAspect = static_cast<double>(g_renderer.GetWidth()) / static_cast<double>(g_renderer.GetHeight());
	const Mat4 matProj = Mat4PerspectiveFovLH(SCR_PI / 4.0f, fAspect, 0.5f, FURTHEST_Z);
	g_renderer.SetProjectionMatrix(matProj);
}

void FreeResources()
{
	FreeTrackVertexBuffer();
	FreeShadowVertexBuffer();
	FreeCarVertexBuffer();
	g_roadTexture.clear();
}

void AppViewInit()
{
	g_renderer.Resize(WINDOW_WIDTH, WINDOW_HEIGHT);
	CreateResources();
}

void AppViewShutdown()
{
	FreeResources();
}

void AppHandleFrameSize(const int cx, const int cy)
{
	// Fill the entire client area — never letterbox. Adjust the projection so we
	// always reveal *more* world than the original 4:3 view, never crop:
	//   - Wider than 4:3  → keep the reference vertical FOV; horizontal FOV grows.
	//   - Taller than 4:3 → keep the reference horizontal FOV; vertical FOV grows.
	const int renderW = std::max(cx, 64);
	const int renderH = std::max(cy, 64);
	constexpr double refAspect = static_cast<double>(WINDOW_WIDTH) / static_cast<double>(WINDOW_HEIGHT);
	constexpr double refFovY = SCR_PI / 4.0;

	const double aspect = std::clamp(static_cast<double>(renderW) / static_cast<double>(renderH), 0.5, 3.0);
	double fovY;
	if (aspect >= refAspect) fovY = refFovY;
	else fovY = 2.0 * atan(tan(refFovY * 0.5) * refAspect / aspect);

	g_renderer.Resize(renderW, renderH);
	g_renderer.SetProjectionMatrix(Mat4PerspectiveFovLH(fovY, aspect, 0.5f, FURTHEST_Z));
}

void OnFrameRender(const TrackState& t, const GameModeType GameMode, const double fTime)
{
	const GameViewState view = GetGameViewState();
	const GameState& game = GetGameState();

	if (g_syncedTrackRevision != view.trackRevision)
	{
		CreateTrackVertexBuffer(t);
		g_syncedTrackRevision = view.trackRevision;
	}

	g_renderer.BeginFrame();
	g_renderer.SetViewMatrix(BuildViewMatrix(view, GameMode));

	// Draw Backdrop
	DrawBackdrop(g_renderer, view.viewpointY, view.viewpointXAngle, view.viewpointYAngle, view.viewpointZAngle);

	// Draw Track
	const Mat4 matWorldTrack = Mat4::Identity();
	g_renderer.SetWorldMatrix(matWorldTrack);
	DrawTrack(t, GameMode, g_renderer, game.player_current_piece, game.player_current_segment, g_roadTexture);

	switch (GameMode)
	{
	case TRACK_MENU: break;

	case TRACK_PREVIEW:
	case GAME_IN_PROGRESS:
	case GAME_OVER:
		// Draw Opponent's Car, over its shadow on the road
		g_renderer.BeginGroup(Placement::Nearest);
		g_renderer.SetWorldMatrix(matWorldTrack);
		DrawOpponentShadow(g_renderer);
		g_renderer.SetWorldMatrix(BuildOpponentCarTransform(view));
		DrawCar(g_renderer);
		g_renderer.EndGroup();

		if (GameMode != TRACK_PREVIEW && view.outsideView)
		{
			// Draw Player1's Car
			DrawPlayerCar(g_renderer, view);
		}
		break;
	}

	RenderText(fTime, t, game, view, GameMode);
}

void AppDraw(render::draw_context& dc, const core::recti bounds)
{
	if (bounds.width() != g_renderer.GetWidth() || bounds.height() != g_renderer.GetHeight())
		AppHandleFrameSize(bounds.width(), bounds.height());

	const double fTime = core::now();
	OnFrameRender(GetTrackState(), GetGameViewState().mode, fTime);

	g_renderer.Draw(dc, bounds.top_left());

	// The frame rate Show Stats shows.
	g_fpsFrameCount++;
	if (fTime - g_fpsTime >= 1.0)
	{
		g_fps = static_cast<double>(g_fpsFrameCount) / (fTime - g_fpsTime);
		g_fpsFrameCount = 0;
		g_fpsTime = fTime;
	}
}

std::vector<ui::command_ptr> BuildGameMenu()
{
	auto menus = BuildGameMenuItems();
	for (size_t index = 0; index < menus.size(); ++index)
	{
		menus[index]->menu = [index]
		{
			const auto current = BuildGameMenuItems();
			return current[index]->menu ? current[index]->menu() : std::vector<ui::command_ptr>{};
		};
	}
	return menus;
}
