#pragma once
#include "case_builder.h"
#include <string>

// 常见连接器开口库：按型号给出标准面板开口尺寸（宽 × 高，mm），
// 生成带 0.2mm 装配余量的圆角矩形轮廓。全部为硬编码表，无外部依赖。
bool connectorSize(const std::string& name, float& w, float& h);
Profile connectorProfile(const std::string& name, float centerU, float centerV, float tol);
std::string connectorList();          // 供报错信息列出可用型号
