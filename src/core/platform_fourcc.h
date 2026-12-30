#pragma once

#include <cstdint>

#ifdef __linux__
#include <linux/videodev2.h>
#else
#define KAM_FOURCC(a,b,c,d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))
#define V4L2_PIX_FMT_YUYV KAM_FOURCC('Y','U','Y','V')
#define V4L2_PIX_FMT_UYVY KAM_FOURCC('U','Y','V','Y')
#define V4L2_PIX_FMT_MJPEG KAM_FOURCC('M','J','P','G')
#define V4L2_PIX_FMT_JPEG KAM_FOURCC('J','P','E','G')
#define V4L2_PIX_FMT_NV12 KAM_FOURCC('N','V','1','2')
#define V4L2_PIX_FMT_NV21 KAM_FOURCC('N','V','2','1')
#define V4L2_PIX_FMT_YUV420 KAM_FOURCC('Y','U','1','2')
#define V4L2_PIX_FMT_RGB24 KAM_FOURCC('R','G','B','3')
#define V4L2_PIX_FMT_BGR24 KAM_FOURCC('B','G','R','3')
#define V4L2_PIX_FMT_GREY KAM_FOURCC('G','R','E','Y')
#define V4L2_CTRL_TYPE_CTRL_CLASS 0
#define V4L2_CTRL_TYPE_INTEGER 1
#define V4L2_CTRL_TYPE_BOOLEAN 2
#define V4L2_CTRL_TYPE_MENU 3
#define V4L2_CTRL_TYPE_BUTTON 4
#define V4L2_CTRL_TYPE_INTEGER64 5
#define V4L2_CTRL_TYPE_BITMASK 8
#define V4L2_CTRL_TYPE_INTEGER_MENU 9
#define V4L2_CTRL_FLAG_DISABLED 0x0001u
#define V4L2_CTRL_FLAG_GRABBED 0x0002u
#define V4L2_CTRL_FLAG_READ_ONLY 0x0004u
#define V4L2_CTRL_FLAG_INACTIVE 0x0010u
#endif
