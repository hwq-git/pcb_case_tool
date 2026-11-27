#pragma once
#include <cmath>

struct Vec2 {
    float x, y;
    Vec2() : x(0), y(0) {}
    Vec2(float a, float b) : x(a), y(b) {}
};

struct Vec3 {
    float x, y, z;
    Vec3() : x(0), y(0), z(0) {}
    Vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    Vec3 operator+(const Vec3& o) const { return Vec3(x+o.x, y+o.y, z+o.z); }
    Vec3 operator-(const Vec3& o) const { return Vec3(x-o.x, y-o.y, z-o.z); }
    Vec3 operator*(float s) const { return Vec3(x*s, y*s, z*s); }
    Vec3 operator/(float s) const { return Vec3(x/s, y/s, z/s); }
    Vec3& operator+=(const Vec3& o) { x+=o.x; y+=o.y; z+=o.z; return *this; }
};
static inline Vec3 operator*(float s, const Vec3& a) { return a*s; }
static inline float dot(const Vec3& a, const Vec3& b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return Vec3(a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x);
}
static inline float length(const Vec3& a) { return std::sqrt(dot(a,a)); }
static inline Vec3 normalize(Vec3 a) {
    float l = length(a);
    return a / (l > 1e-8f ? l : 1.0f);
}

// 列主序 4x4 矩阵，与 OpenGL uniformMatrix4fv(GL_FALSE) 兼容
struct Mat4 {
    float m[16];
    Mat4() { identity(); }
    void identity() {
        for (int i=0;i<16;++i) m[i]=0.0f;
        m[0]=m[5]=m[10]=m[15]=1.0f;
    }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r;
        for (int c=0;c<4;++c)
            for (int row=0;row<4;++row) {
                float s=0.0f;
                for (int k=0;k<4;++k) s += m[k*4+row] * b.m[c*4+k];
                r.m[c*4+row]=s;
            }
        return r;
    }
    static Mat4 perspective(float fovyRad, float aspect, float near, float far) {
        Mat4 r;
        float f = 1.0f/std::tan(fovyRad*0.5f);
        float nf = 1.0f/(near-far);
        r.m[0]=f/aspect; r.m[5]=f;
        r.m[10]=(far+near)*nf; r.m[11]=-1.0f;
        r.m[14]=2.0f*far*near*nf; r.m[15]=0.0f;
        return r;
    }
    static Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& worldUp) {
        Vec3 f=normalize(center-eye);
        Vec3 s=normalize(cross(f,worldUp));
        Vec3 u=cross(s,f);
        Mat4 r;
        r.m[0]=s.x; r.m[4]=s.y; r.m[8]=s.z;  r.m[12]=-dot(s,eye);
        r.m[1]=u.x; r.m[5]=u.y; r.m[9]=u.z;  r.m[13]=-dot(u,eye);
        r.m[2]=-f.x;r.m[6]=-f.y;r.m[10]=-f.z;r.m[14]=dot(f,eye);
        r.m[3]=0;   r.m[7]=0;   r.m[11]=0;   r.m[15]=1;
        return r;
    }
    static Mat4 translate(float x, float y, float z) {
        Mat4 r; r.m[12]=x; r.m[13]=y; r.m[14]=z; return r;
    }
    static Mat4 scale(float x, float y, float z) {
        Mat4 r; r.m[0]=x; r.m[5]=y; r.m[10]=z; return r;
    }
};
