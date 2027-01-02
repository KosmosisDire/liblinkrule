// The same as bullet.steps, by hand: a sphere falls on a plane, and what touches is asked for.
#include <btBulletDynamicsCommon.h>
#include <cstdio>
#include <cstring>

static void print(long long n) { std::printf("%lld\n", n); }
static void bits(btScalar f) {
    unsigned n;
    std::memcpy(&n, &f, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}

static btTransform where;
static long long moved, touched;

struct Motion : btMotionState {
    void getWorldTransform(btTransform& t) const override { t = where; }
    void setWorldTransform(const btTransform& t) override {
        where = t;
        ++moved;
    }
};

struct Contact : btCollisionWorld::ContactResultCallback {
    btScalar addSingleResult(btManifoldPoint& point, const btCollisionObjectWrapper*, int, int, const btCollisionObjectWrapper*, int, int) override {
        ++touched;
        bits(point.m_normalWorldOnB.m_floats[1]);
        return 0;
    }
};

int main() {
    btDefaultCollisionConfiguration configuration;
    btCollisionDispatcher dispatcher(&configuration);
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world(&dispatcher, &broadphase, &solver, &configuration);
    world.setGravity(btVector3(0, -10, 0));
    bits(world.getGravity().m_floats[1]);

    btStaticPlaneShape plane(btVector3(0, 1, 0), 0);
    btSphereShape sphere(0.5f);
    btRigidBody::btRigidBodyConstructionInfo still(0, nullptr, &plane);
    btRigidBody ground(still);
    world.addRigidBody(&ground);

    where.setIdentity();
    where.setOrigin(btVector3(0.25f, 3, -1));
    Motion motion;
    btVector3 inertia(0, 0, 0);
    sphere.calculateLocalInertia(2, inertia);
    bits(inertia.m_floats[0]);
    btRigidBody::btRigidBodyConstructionInfo falling(2, &motion, &sphere, inertia);
    btRigidBody body(falling);
    world.addRigidBody(&body);
    print(world.getNumCollisionObjects());

    for (int i = 0; i < 12; ++i) {
        for (int k = 0; k < 10; ++k) world.stepSimulation(0.0166f, 10, 0.0166f);
        const btVector3& at = body.getCenterOfMassPosition();
        bits(at.m_floats[0]);
        bits(at.m_floats[1]);
        bits(where.getOrigin().m_floats[1]);
        bits(body.getLinearVelocity().m_floats[1]);
    }
    print(moved);

    Contact contact;
    contact.m_closestDistanceThreshold = 0.125f;
    print(contact.m_collisionFilterMask);
    world.contactTest(&body, contact);
    print(touched);
    contact.m_collisionFilterGroup = 0; // the function that is not overridden says no then
    world.contactTest(&body, contact);
    print(touched);

    world.removeRigidBody(&body);
    world.removeRigidBody(&ground);
    print(world.getNumCollisionObjects());
}
