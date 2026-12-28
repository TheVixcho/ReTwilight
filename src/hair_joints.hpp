#pragma once

#include "hair.hpp"

#include "JSystem/J3DGraphAnimator/J3DJoint.h"
#include "JSystem/J3DGraphBase/J3DSys.h"

namespace hair_joints {

using hair::V3;
constexpr int kMaxJoints = 16;

struct Joint {
    V3 angle;
    V3 speed;
    V3 position;
    V3 motion;
    bool known = false;
};

struct State {
    J3DModelData* data = nullptr;
    J3DModel* model = nullptr;
    J3DJointCallBack previous[kMaxJoints] = {};
    Joint joint[kMaxJoints];
    float strength = 1.0f;
    V3 wind;
    float time = 0;
    int calls = 0;
};
inline State g_state;

inline V3 cross(V3 a, V3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline void rotate_about_joint(Mtx m, V3 rotation) {
    const float angle = hair::length(rotation);
    if (angle < 1e-4f) {
        return;
    }
    const V3 axis = rotation * (1.0f / angle);
    const float c = std::cos(angle), s = std::sin(angle);
    for (int column = 0; column < 3; ++column) {
        const V3 v{m[0][column], m[1][column], m[2][column]};
        const V3 r = v * c + cross(axis, v) * s + axis * (hair::dot(axis, v) * (1.0f - c));
        m[0][column] = r.x;
        m[1][column] = r.y;
        m[2][column] = r.z;
    }
}

// Gravity, inertia and wind on one hair joint of Link's model, once per game tick.
inline void swing(J3DModel* model, int index) {
    Joint& joint = g_state.joint[index];
    Mtx m;
    std::memcpy(m, model->getAnmMtx(index), sizeof(Mtx));
    const MtxP head = model->getAnmMtx(0);

    const V3 position{m[0][3], m[1][3], m[2][3]};
    V3 motion = position - joint.position;
    if (!joint.known || hair::length(motion) > 80.0f) {
        joint = {};
        joint.known = true;
        motion = {};
    }
    V3 acceleration = motion - joint.motion;
    joint.position = position;
    joint.motion = motion;
    const float strongest = 1.5f;
    const float size = hair::length(acceleration);
    if (size > strongest) {
        acceleration = acceleration * (strongest / size);
    }

    const V3 rest = hair::normalize({head[0][1], head[1][1], head[2][1]});
    const float g = 980.0f / (30.0f * 30.0f);
    const V3 pull = hair::normalize(V3{0, -g, 0} - acceleration * 0.6f);
    const V3 axis = cross(rest, pull);
    const float sine = hair::length(axis);
    V3 target;
    if (sine > 1e-4f) {
        float angle = std::atan2(sine, hair::dot(rest, pull));
        const float freedom = index >= 4 ? 0.6f : 0.4f;
        angle = std::min(angle * freedom * g_state.strength, 0.75f);
        target = axis * (angle / sine);
    }
    const float gust = std::sin(g_state.time * 2.1f + index) * std::sin(g_state.time * 0.9f);
    target = target + cross(V3{0, -1, 0}, g_state.wind) * (0.6f + 0.4f * gust);

    joint.speed = (joint.speed + (target - joint.angle) * 0.22f) * 0.62f;
    joint.angle = joint.angle + joint.speed;

    rotate_about_joint(m, joint.angle);
    model->setAnmMtx(index, m);
    std::memcpy(J3DSys::mCurrentMtx, m, sizeof(Mtx));
}

inline int callback(J3DJoint* joint, int timing) {
    const int index = joint->getJntNo();
    if (index <= 0 || index >= kMaxJoints) {
        return 1;
    }
    if (g_state.previous[index] != nullptr) {
        g_state.previous[index](joint, timing);
    }
    J3DModel* model = j3dSys.getModel();
    if (timing == 0 && model != nullptr && model == g_state.model) {
        ++g_state.calls;
        swing(model, index);
    }
    return 1;
}

// Restores the original joint callbacks.
inline void detach(J3DModel* current) {
    if (g_state.data != nullptr && current != nullptr && current->getModelData() == g_state.data) {
        for (int i = 1; i < kMaxJoints && i < g_state.data->getJointNum(); ++i) {
            J3DJoint* joint = g_state.data->getJointNodePointer(i);
            if (joint->getCallBack() == callback) {
                joint->setCallBack(g_state.previous[i]);
            }
        }
    }
    g_state.data = nullptr;
    g_state.model = nullptr;
}

// Hooks the joint callbacks. Call every frame: the game resets them.
inline void attach(J3DModel* model) {
    J3DModelData* data = model->getModelData();
    if (g_state.data != data) {
        g_state.data = data;
        for (int i = 0; i < kMaxJoints; ++i) {
            g_state.previous[i] = nullptr;
            g_state.joint[i] = {};
        }
    }
    g_state.model = model;
    for (int i = 1; i < kMaxJoints && i < data->getJointNum(); ++i) {
        J3DJoint* joint = data->getJointNodePointer(i);
        if (joint->getCallBack() != callback) {
            g_state.previous[i] = joint->getCallBack();
            joint->setCallBack(callback);
        }
    }
}

}
