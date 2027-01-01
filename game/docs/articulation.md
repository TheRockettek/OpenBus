# Inspect an articulated bus

The native host follows the chain of sections declared by a leading `.bus`. The vehicle library solves their motion and publishes a pin-load estimate for each joint. The HUD and CSV read the same observations. The display is passive. Opening it never sends a vehicle trigger, changes an axle force or releases a hitch.

See [vehicle motion](vehicle.md#articulated-buses) for the coupling constraints and suspension. See [collision checks](collision.md) for the separate body sweep. For visual panels and poses, see [the graphics boundary](rendering.md).

## Drive and display

Start with an installed leading vehicle. The second example needs the three-section Van Hool definition. The first can use the native substitute body if the original geometry cannot be read.

```sh
./omsi-linux --bus MAN_NL_NG/MAN_GN92_main.bus --coupling 1
./omsi-linux --bus VanHool_A3xx/VHA32598_Main.bus --coupling 2
```

- **Shift + F3** from the road view cycles through joint 1, joint 2 if fitted, any further joints and off. A rigid vehicle reports that it has no joint. An invalid startup index is an error. F3 without Shift returns to the exterior camera.
- The panel stays live as the bus turns. With two joints selected in turn, the first compares the head to the middle section and the second compares the middle to the tail. “Body” always refers to the **immediate parent**. A manual sale has priority over the gauge window. F9 mirror previews return when the joint panel closes. Shift + F9 can remain open alongside it.
- The top line gives the selected joint and total joint count. Yaw and pitch give the parent angle minus the trailing section angle, in degrees. Right is positive yaw. Positive pitch places the parent nose higher relative to the tail. Speed is the signed speed at the trailing axle, expressed in km/h.
- The white tick marks zero. Force bars extend to ±50 kN and the blue torque bar to ±15 kN·m. Numbers retain the full reading beyond these limits and the corresponding bar turns amber. Missing road support clears force readings instead of carrying an earlier estimate forward.
- World X, Y and Z follow the native map axes, with Y up. Body right, up and forward rotate those same three components into the parent basis. A positive forward force pushes the parent. A negative value pulls it back. In a pusher bus the driven axle can supply positive forward thrust through the first pin. A trailer without power normally pulls back during acceleration.
- **Drive torque** is the total requested wheel torque from the shared script, before traction limits and division among driven axles. It can be the same at multiple pins. Use the separate per-axle effort column to see which section is propelling the bus.

## Rolling handoff

A moving [scheduled service](duties.md) has a lane, a position on that lane and a speed. It has no simulated hitch angles or trailer wheel histories. Starting every section straight can place a rear axle across the pavement on a bend. The [handoff solver](../native/vehicle/handoff.cpp) retraces the recent lane in plan view, seats the train on the actual road, then supplies individual wheel speeds to the installed transmission during its [startup ramp](vehicle.md#rolling-service-handoff).

### Required lane observations

- The host's [duty validator](../native/app/scheduled_traffic.cpp) rebuilds the directed track and fills `vehicle::Config::approach` only when the selected speed is positive. It collects up to 161 `Mat4` observations, from the oldest through the current station, at half-metre station increments. A discontinuity or the beginning of the validated lane can shorten the available history. A rigid bus ignores these poses. A stationary start skips this operation.
- The coordinate system is metres with Y up, Z forward and X right. Each pose is a finite orthonormal basis satisfying `cross(right, up) = forward` in the native convention, with translation in `m[12..14]`. Its heading is `atan2(forward.x, forward.z)`. The final pose's heading must match `Config::heading` within 0.025 radians. The absolute tile origin may differ. Subtract the last observation's position and add `Config::position`. Elevations used by the tyres come from the surface callback in the start tile frame.
- For each trailing body, add its local front hitch Z minus the parent's rear hitch Z to the origin setback. Add the larger of its rear axle setback and the distance from its origin to its bounding box's back edge. The largest result gives the required history in metres. A 13.2 m extent therefore needs at least 28 poses, covering 27 half-metre steps. A short history returns the required length rounded up. The solver never invents a straight extension.
- The pose must have an up component above 0.7 on Y. Each projected horizontal step must advance more than 0.1 m along the new forward direction and have length under 0.95 m. Absolute changes in elevation must stay below 0.4 m and in heading below 0.15 radians per sample. These allow small centre corrections in curves and reject jumps or reversed runs. The native thresholds are conservative launch checks, separate from the limits in a `.bus`.
- Replaying a journal regenerates the observations from the selected duty and the installed guide. The journal carries the duty and station. It needs no extra snapshot of 161 matrices or copies of the road data. Changes to that data can invalidate replay.

### From the lane to a joint angle

The lane probe follows the tangent at its centre. The physical chassis rolls along its heading at the longitudinal pivot `p` from `[rot_pnt_long]`. With horizontal forward vector `f(θ) = (sin θ, 0, cos θ)` and rebased lane position `P_i`, use `P_i + p × (f(θ_end) − f(θ_i))` as the head origin. This makes the pivot follow exactly the relative lane displacements. At the current station the correction is zero, preserving the chosen origin. The approach supplies the steering history of the head, while the first sample provides the initial straight alignment of the linked sections.

1. At each next sample compute the rear pin's displacement in the current trailer frame. If the forward and right components are `u` and `v` and the horizontal pin-to-axle arm is `a`, advance its heading by `2 × atan2(v, 2a + u)`. This constrains lateral slip at the midpoint heading. The [same projection](../native/vehicle/articulation.cpp) is used by ordinary forward and reverse motion.
2. Place the trailer by making its front pin coincide with the new rear pin. Use the old and new trailer transforms for the next section's parent. The per-joint yaw limit comes from `[coupling_front_character]`. Reaching a limit within the final required history rejects the candidate. An earlier saturated bend may settle out before that distance.
3. Divide the unwrapped change of heading over the last 3 m, or the available shorter interval, by its station distance to obtain the initial curvature `k`. Reject a turn tighter than the bus can steer or a speed requiring more than `0.9 × μ × 9.81` m/s² of lateral acceleration. The friction factor is read from the simulation's current `streetcond` at initialization. The application may apply its selected weather later. Integrated motion uses the live condition on every subsequent step.
4. At fixed origin and heading, sample all contact patches and solve spring equilibrium and pin alignment three times. Pitch changes move the patches slightly. The iterations capture these shifts. A missing patch, gross body tilt, unloaded trailer wheel or compression beyond 0.5 m rejects the handoff. Each rear axle centre must lie within 1.75 m of a recent lane segment. The search covers the required history plus 5 m, so an older nearby lap cannot justify a misplaced section.
5. With collision queries enabled, test one proposed 20 ms forward movement across all sections. A reported obstacle rejects the launch with the relevant section number. Historical movement is never sent to the collision system. This is a short initial clearance check. A positive result does not guarantee that the remaining route suits the vehicle's length or turning circle.

### Initial wheel speeds and loads

The head begins at the scheduled speed `V`, with yaw rate `V × k`. Propagate each pin's speed to the following body just as in the normal tyre solver. For parent forward speed `s`, yaw rate `ω`, pivot `p` and rear pin `(x, y, z)`, the pin's forward and right components are `u = s − ωx` and `v = ω(z − p)`. Let `δ` be parent heading minus trailer heading, `d` the front pin's longitudinal distance ahead of its axle and `h` the front pin's lateral offset. Then

```text
trailer yaw rate = (u sin δ + v cos δ) / d
trailer axle speed = u cos δ − v sin δ + h × trailer yaw rate
wheel speed at lateral offset x = trailer axle speed − x × trailer yaw rate
```

The launch requires each axle speed to exceed 40% and remain below 150% of the scheduled speed. A driven rear axle can trace a smaller radius, so script `Velocity` from the driven wheels may differ from `Velocity_Ground`. The latter must still equal `3.6 × V` within 0.005 km/h. The same angular and translational ratios drive the entire startup ramp.

The first accepted pose publishes joint angles and wheel speeds and seeds the previous yaw rates and axle speeds used by the passive force observer. Its `valid` flag remains false until the first integrated road tick supplies actual tyre efforts. Treating the whole launch speed as a change over 20 ms would otherwise create a false impulse in the first gauge sample. This setup is a reconstruction for the native host. Unknown prior engine temperatures, brake histories and exact joint trajectories are not persisted by the lightweight scheduler.

### Verification and refusal

The [two-joint fixture](../tests/vehicle/vehicle.cpp) exercises left and right turns across the ±π heading wrap, relative origins, a straight transfer, continuity of pin loads and the first 20 ms of motion. It also constructs a truncated approach, a nonfinite frame, a jump, a wrong heading, excessive curvature, missing ground and a blocked trailing body. The [installed vehicle test](../tests/vehicle/rolling.cpp) runs both directions of a 40 m radius curve at 4.5 m/s on a graded and banked road. Where installed it selects the GN92, AG280 and three-section Van Hool A325. The checks compare repeated final poses, script state, seed and rear angular rates with the same passenger load.

A refused transfer leaves the original parked bus unchanged. Select a later passenger call through `--relief-stop` or choose a different vehicle. A successful transfer permits normal [coupling gauges](#drive-and-display) and per-section [trace output](#csv-and-terminal-output).

### Installed handoff example

```sh
./omsi-linux --time 04:08:10 --take-duty 1 --bus MAN_NL_NG/MAN_GN92_main.bus \
  --verify-trip --collisions --stop-report --coupling 1
./omsi-linux --time 04:11:50 --take-duty 1 --bus VanHool_A3xx/VHA32598_Main.bus \
  --verify-trip --collisions --stop-report --coupling 2
```

These are route 76 on the local Grundorf installation, with the default civil date and no estimated starting load. Use `--list-duties` to confirm the ID on other maps. At 04:08:10 the projected origin is 220.882 m along the guide, leaving six calls. At 04:11:50 it is 885.962 m along the guide at 3.21205 m/s, leaving three. Both start in motion. With all sections registered in the traffic simulation, the GN92, AG280/1979 and Van Hool A325 each served the remaining three calls with zero reported contacts, impacts or missing-ground ticks and finished parked. The second run covers approximately 395 m. On the first service, the GN92 and A325 gave identical direct and resumed journals and matching last 275 trace rows when the 600-tick drive was split at tick 325 using the [checkpoint procedure](duties.md#checkpoint-extension).

The traffic host tests other road users against the separate moving footprints of the player head and each linked section. That distinction matters while the rear is still passing through an intersection or over a kerbside lane. A single head-length obstacle can leave a following car unaware of an occupied rear section. The ordinary player collision queries also inspect each body and report which section met the obstacle.

## Record a steering reversal

This fixture starts from the default Grundorf position with normal automatic transmission, releases the brake, moves off, steers one way, reverses the steering, straightens the steering wheel and stops. It does not reverse the gearbox. Its purpose is to exercise two adjacent pins, independently of route choice.

```sh
mkdir -p build/validation
./omsi-linux --headless --bus VanHool_A3xx/VHA32598_Main.bus --no-traffic \
  --drive examples/coupling.drive --frames 950 --trace build/validation/joints.csv \
  --save build/validation/joints.omsi
./omsi-linux --resume build/validation/joints.omsi --coupling 2
```

The [drive file](../examples/coupling.drive) runs for 19 simulated seconds with the indicated tick count. A reference run on the installed vehicle reached 14.89 km/h and covered 18.49 m. The peak absolute angles at the two pins were 0.2994 and 0.1894 radians. Both the final save and the entire CSV matched byte-for-byte in a repeated run with `--coupling 2`. This comparison uses identical input and build settings.

### CSV and terminal output

The ordinary [trace fields](validation.md#trace-and-diagnostics-reference) come first. Each trailing section adds a group prefixed by `joint1_`, `joint2_` and so on. The HUD and CSV use one-based joint numbering. Script variables such as `articulation_0_alpha` start at zero and carry degrees. Columns appear in this order.

| Suffix | Unit and meaning |
|---|---|
| `valid` | 1 when there is a force estimate. Ignore the force and rate fields when it is zero |
| `yaw_rad`, `pitch_rad` | Relative joint angles in radians |
| `rate_rad_s` | Angular rate of the trailing section about the up axis, in radians per second. This is the rate of its own heading |
| `speed_m_s` | Signed trailing axle speed in metres per second |
| `axle_n` | Longitudinal effort after applied drive, braking and rolling resistance at this axle, in newtons |
| `torque_nm` | Whole-vehicle wheel command in newton metres |
| `world_x_n`, `world_y_n`, `world_z_n` | Estimated force of this section and its descendants on the parent, in world axes |
| `parent_x_n`, `parent_y_n`, `parent_z_n` | Same vector resolved along the parent's right, up and forward axes |

There is one terminal `trailer=` line per section after the head. Each includes `section`, `articulation_rad`, `pitch_rad`, `pin_load_valid`, `axle_effort_n`, `wheel_torque_nm`, `pin_world_n` and `pin_parent_n`. Each vector is three comma-separated values. Use the CSV for high-resolution comparison.

## How the estimate works

The source is [Dynamics::observe_couplings](../native/vehicle/articulation.cpp). Its results are stored in `vehicle::Trailer::coupling`, a [CouplingLoad](../native/vehicle/vehicle.hpp) value. The [tyre solver](../native/vehicle/dynamics.cpp) calculates the original commands, contact limits and shared resistance impulse. The observer reads those results after the joint poses have been updated. Its history holds each axle's previous speed and each section's previous yaw rate. Placement and settling reset the derivatives. The observer never writes into the script variables.

1. **Mass and support.** The mass balance apportions passenger mass in proportion to the unloaded section masses. Starting at the rear, solve the static vertical moment about the front pin to determine each section's axle load mass. The following section's pin reaction is included at the rear coupling position. The remainder passes to the next section toward the front.
2. **Available effort.** For each trailer wheel collect the engine force after longitudinal traction limits and the available braking plus rolling drag. The full vehicle can use only the fraction of resistance that removes the free velocity in one tick. Limit `free_speed × total_mass / (dt × resistance)` to the interval −1 through 1. Zero resistance gives zero fraction. The axle effort is the delivered force minus this signed fraction times drag, with the axle velocity ratio providing its direction.
3. **Road basis.** Average the two terrain normals under that axle and normalize to give up. The cross product of up with the heading vector gives the right axis after normalization. Right crossed with up gives the longitudinal tangent. This is the basis for the force balance. The HUD's local basis later includes the full parent roll and pitch.
4. **Acceleration.** Let `d` be the distance from the axle to the section origin measured toward the nose, `v` its signed speed and `ω` its yaw rate. Use the finite differences `a_v` and `α` of speed and yaw rate. Longitudinal acceleration at the origin is `a_v − d ω²` and lateral acceleration is `v ω + d α`. The no-slip approximation constrains the axle's lateral velocity.
5. **Force balance.** Work from tail to head. Add the force from the next pin, section mass times gravity minus inertial acceleration, axle normal support and axle effort along the tangent. The normal support is the static load mass times 9.81 m/s² times the normal's vertical component.
6. **Yaw balance.** The no-slip constraint supplies an implicit lateral tyre reaction. Take moments about the axle to eliminate that unknown. Use the offset of each pin, the longitudinal pin force, section centre acceleration and authored yaw inertia. Divide the residual moment by the front-pin-to-axle arm to obtain the lateral component of pin force. Pass the resulting world vector to the previous section.
7. **Local axes.** Dot the world force with the parent transform's right, up and forward basis vectors. This changes direction coordinates and preserves the length. The parent origin plays no role in rotating a force vector.

The estimates have limits. Static normal support omits suspension transients, momentary unloading and full pitch and roll coupling. The yaw calculation uses a single constrained axle per attached section. A hard contact, a rapid change of support or a low update rate can create a large acceleration difference. The values are for simulator development. The model does not attempt engineering load certification or exact agreement with a reference dynamic solver.

### Checks

- The [synthetic joint fixture](../tests/vehicle/vehicle.cpp) has a 3,000 kg trailer with 2,250 kg supported at its axle. At rest the expected reaction on the head is −750 × 9.81 N on world Y. In a straight launch the 3,000 N·m command produces 6,000 N of total drive and the rear axle loses 100 N to rolling drag. With 500 N of head resistance and total mass 8,000 kg, acceleration is 0.675 m/s². The expected longitudinal pin push is 5,900 − 3,000 × 0.675 = 3,875 N.
- Other fixture checks include a saturated turn, reversing, a sloping and banked surface, missing road under the last axle, the final body contacting an obstacle and the parent-to-world rotation on a two-joint chain.
- The [installed host test](../tests/app/installed.py) verifies matching vector magnitudes for every row and both pins of the steering reversal. In the reference run the largest absolute differences after CSV rounding were below 0.002 N. The [SDL input test](../tests/app/controls.cpp) cycles both pins, checks the panel texts and confirms that six requested ticks advance while inspecting the joints.

## Recovery evidence

The [original form](../recovered/forms.html#Tform_gelenkbus) contains seven `TGauge` controls. The streamed `MinValue` and `MaxValue` are −50,000 and 50,000 for gauges 1–3 and 5–7, and −15,000 and 15,000 for gauge 4. In the reference executable, the Ghidra MCP decompilation at `007e131c` shows the first three updates drawing the vector at object offsets `0x888` through `0x890` for the selected coupling. The fourth reads a neighbouring vehicle field. The caption identifies the drive moment. The free-motion routine at `007e2860` updates three local components at form offsets `0x3b8`, `0x3c0` and `0x3c4`. The gauge routine at `00640db8` clamps a requested reading to its minimum and maximum. The legacy window labels order axes X, Z, Y. The native panel names its own axes explicitly.

The two handlers at `007c7ca0` and `007c7cb4` invert separate debug bits. The resource labels are LKW-Mode and Release Link. These two switches are absent from the native panel. The native pin is a kinematic constraint used by the vehicle, collision sweeps, passenger layout and scene. The panel exposes observations of that connected chain. See the [form index](forms.md) and [source recovery procedure](recovery.md).
