// The same as jolt.steps, by hand: a ball falls on a floor. The layers, the filters and the listeners are the user's own classes.
#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <cstdio>
#include <cstring>
using namespace JPH;

static void print(long long n) { std::printf("%lld\n", n); }
static void bits(float f) {
    unsigned n;
    std::memcpy(&n, &f, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}

struct Layers : BroadPhaseLayerInterface {
    uint GetNumBroadPhaseLayers() const override { return 2; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer layer) const override { return BroadPhaseLayer(static_cast<uint8>(layer)); }
    const char* GetBroadPhaseLayerName(BroadPhaseLayer) const override { return "a layer"; }
};
struct Against : ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return a + b.GetValue() > 0; }
};
struct Pairs : ObjectLayerPairFilter {
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override { return a + b > 0; }
};
struct Awake : BodyActivationListener {
    void OnBodyActivated(const BodyID& id, uint64 data) override {
        print(id.GetIndex());
        print(static_cast<long long>(data));
    }
    void OnBodyDeactivated(const BodyID&, uint64 data) override { print(static_cast<long long>(data)); }
};
static long long touched;
struct Contacts : ContactListener {
    ValidateResult OnContactValidate(const Body& one, const Body&, RVec3Arg offset, const CollideShapeResult& found) override {
        print(static_cast<long long>(one.GetUserData()));
        bits(offset.GetY());
        bits(found.mPenetrationAxis.GetY());
        return ValidateResult::AcceptContact;
    }
    void OnContactAdded(const Body&, const Body&, const ContactManifold& manifold, ContactSettings& settings) override {
        ++touched;
        bits(manifold.mWorldSpaceNormal.GetY());
        print(manifold.mRelativeContactPointsOn1.size());
        settings.mCombinedRestitution = 0.5f;
    }
};
struct But : BodyFilter {
    BodyID body;
    bool ShouldCollide(const BodyID& id) const override { return id != body; }
};

int main() {
    RegisterDefaultAllocator();
    Factory factory;
    Factory::sInstance = &factory;
    RegisterTypes();
    {
        Layers layers;
        Against against;
        Pairs pairs;
        Awake awake;
        Contacts contacts;
        PhysicsSystem world;
        world.Init(16, 0, 64, 64, layers, against, pairs);
        world.SetBodyActivationListener(&awake);
        world.SetContactListener(&contacts);

        BoxShapeSettings wide(Vec3(100, 1, 100), 0.05f);
        wide.SetEmbedded();
        ShapeSettings::ShapeResult made = wide.Create();
        print(made.IsValid());
        const Ref<Shape>& box = made.Get();
        print(box->GetRefCount());
        SphereShape ball(0.5f);
        ball.SetEmbedded();
        {
            BodyCreationSettings still(box, RVec3(0, -1, 0), Quat::sIdentity(), EMotionType::Static, 0);
            still.mUserData = 7;
            print(box->GetRefCount());
            BodyInterface& bodies = world.GetBodyInterface();
            const BodyID floor = bodies.CreateAndAddBody(still, EActivation::DontActivate);

            bits(ball.GetVolume());
            BodyCreationSettings falling(&ball, RVec3(0.25f, 2, 0), Quat::sIdentity(), EMotionType::Dynamic, 1);
            falling.mUserData = 8;
            const BodyID body = bodies.CreateAndAddBody(falling, EActivation::Activate);
            bodies.SetLinearVelocity(body, Vec3(0.5f, -5, 0));
            print(world.GetNumBodies());

            TempAllocatorMalloc memory;
            JobSystemSingleThreaded jobs(2048);
            for (int i = 0; i < 12; ++i) {
                EPhysicsUpdateError wrong = EPhysicsUpdateError::None;
                for (int k = 0; k < 30; ++k) wrong = world.Update(0.0166f, 1, &memory, &jobs);
                print(static_cast<long long>(wrong));
                const RVec3 at = bodies.GetCenterOfMassPosition(body);
                bits(at.GetX());
                bits(at.GetY());
                bits(bodies.GetLinearVelocity(body).GetY());
            }
            print(touched);
            print(bodies.IsActive(body));

            But but;
            but.body = body;
            RayCastResult hit;
            print(world.GetNarrowPhaseQuery().CastRay(RRayCast(RVec3(3, 4, 0), Vec3(0, -8, 0)), hit, {}, {}, but));
            bits(hit.mFraction);
            print(hit.mBodyID == floor);

            bodies.RemoveBody(body);
            bodies.DestroyBody(body);
            bodies.RemoveBody(floor);
            bodies.DestroyBody(floor);
            print(world.GetNumBodies());
        }
        print(box->GetRefCount());
    }
    UnregisterTypes();
}
