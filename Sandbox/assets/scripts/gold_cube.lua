-- gold_cube.lua — Lesson 20: the gold cube's behaviour, in Lua.
--
-- Everything in this file can be edited WHILE THE SANDBOX RUNS.
-- Save the file and the ScriptSystem hot-reloads it within half a
-- second: no rebuild, no restart, the cube keeps its place in the
-- world. Try it — change HOP_INTERVAL to 1.5 and watch.
--
-- State declared with `local` at file scope lives in this instance's
-- own environment table. If a second cube ran this same file, it
-- would get its OWN timer and landing count — instances are isolated
-- even though the source is shared.

local HOP_INTERVAL = 4.0   -- seconds between hops, once settled
local HOP_IMPULSE  = 5.0   -- kg*m/s upward (same pop as the Space key)
local HARD_LANDING = 6.0   -- m/s: above this, a landing earns a bonus bounce

local timer = 0.0
local landings = 0

function OnCreate(self)
    pink.log("gold_cube.lua attached to " .. pink.getName(self))
end

function OnUpdate(self, dt)
    timer = timer + dt
    if timer < HOP_INTERVAL then
        return
    end
    timer = 0.0

    -- Only hop from rest. Hopping mid-bounce would stack impulses and
    -- launch the cube into orbit — gameplay rules like this are
    -- exactly what scripts are for: cheap to write, cheap to change.
    local vx, vy, vz = pink.getVelocity(self)
    local speedSquared = vx * vx + vy * vy + vz * vz
    if speedSquared > 0.01 then
        return
    end

    pink.applyImpulse(self, 0.0, HOP_IMPULSE, 0.0)
    local x, y, z = pink.getPosition(self)
    pink.playSound("assets/audio/click.wav", x, y, z, 0.5)
    pink.log(string.format("hop! (t=%.1fs)", pink.time()))
end

-- Contacts are queued by the physics callback and delivered here,
-- OUTSIDE the solver, so applyImpulse is safe. The drop from 4 m
-- lands at ~8.9 m/s; restitution 0.4 rebounds at ~3.5 m/s, and the
-- bonus impulse below brings the next landing to ~5.5 m/s — under
-- HARD_LANDING, so the bonus fires exactly once per drop. Do the
-- arithmetic before you tune the threshold; scripts make tuning
-- cheap, not unnecessary.
function OnContact(self, other, speed, x, y, z)
    if speed < HARD_LANDING then
        return
    end
    landings = landings + 1
    pink.log(string.format("hard landing #%d at %.1f m/s on %s",
                           landings, speed, pink.getName(other)))
    pink.applyImpulse(self, 0.0, 2.0, 0.0)
end

function OnDestroy(self)
    pink.log("gold_cube.lua detached after " .. landings .. " hard landing(s)")
end
