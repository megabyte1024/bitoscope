/*
 * SPDX-License-Identifier: MIT
 */

layout(push_constant) uniform LaneConstants {
  vec4 band;
  vec4 highColor;
  vec4 lowColor;
  vec4 edgeColor;
  vec4 fillColor;
  vec4 outline;
  vec2 display;
  float lineWidth;
  uint row;
  uint width;
} lane;
