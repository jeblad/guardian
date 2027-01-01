# Project Context: Continuous Authentication with Keystroke Dynamics (Work in Progress)

> **Status:** This is a summary of a discussion with Gemini, translated from Norwegian. It is not a final result, and some statements are wrong, such as the one that nothing can be stored on disk. Where it differs from section 2.10 of the [specification](specification.md), the specification applies.

## 1. Purpose
Develop a local mechanism that detects whether an unauthorized user has taken over a machine that is already unlocked, with the aim of triggering a **screen lock**. The system shall work as one signal among several, but in some cases be able to operate as the primary mechanism. The choice of methods and algorithms is not final.

## 2. Overall Architecture (Fallback Ladder)
The system shall use a Bayesian-inspired model with a few *a priori* signals that are adjusted by *conditionals* (a running trust score / trust budget):
* **Level 1 – Strong a priori signals:** For example biometrics, a proximity sensor or a secure token. While these are active, keystroke dynamics only work as a *conditional* (support/correction).
* **Level 2 – Keystroke dynamics as a priori:** When stronger methods are missing, the typing pattern moves up to become the primary mechanism.
* **Level 3 – Mouse movements (lowest fallback):** *Not* trusted as a starting point. Shall **never** be able to increase or maintain trust, but are used asymmetrically as an indicator of activity (`User Presence`) to speed up the decay over time when verification is missing, and possibly to catch extreme deviations.

## 3. State Model
The system distinguishes between four states:
* **`User Verification`:** Positive confirmation of the right user (builds/maintains trust).
* **`User Presence`:** Physical activity at the machine without confirmation of identity (e.g. use of the mouse).
* **`Unknown User`:** Missing verification without direct suspicion (starts a controlled decay over time; the combination `User Presence + Unknown User` gives a faster decay than an untouched machine).
* **`User Anomaly`:** Active negative evidence of a deviation (can be triggered by keystroke dynamics). Should be able to degrade a strong verification, give fast locking, and only be reset by an explicit re-verification (not by the typing "returning to normal").

## 4. Candidate Signals and Metrics (Under Consideration)
The model must handle users with **unorthodox and improvised finger patterns** (high variance, potentially bimodal distributions). It can therefore not assume standard touch typing, or map keys to specific fingers.
* **Dwell time:** In general, per key category/zone, or per key.
* **Flight time and *rollover*:** Pairs of keys, pairs of categories/zones, or in general.
* **Relative trigram rhythm (independent of speed):**
  $$r = \frac{t_2 - t_1}{t_3 - t_1}$$
  Calculated from `KeyDown` timestamps to avoid negative time during *rollover*, with filtering of pauses for thinking and a check for $t_3 - t_1 = 0$.
* **Habits:** Modifier keys (left vs. right Shift), shortcuts, and patterns of corrections and pauses.
* **Hierarchical fallback / weighting by uncertainty (*shrinkage*):** Weight specific key combinations by the amount of data, e.g. $w = \frac{n}{n + k}$, so that rare combinations with little data fall back on broader categories or get a low weight in the anomaly score.

## 5. Learning, Inference and Security Requirements
* **Slow learning, fast inference:** The long-term model shall be learned slowly to prevent model poisoning, and only be updated with data from sessions with high `User Verification`. Inference shall be fast, on a hybrid sliding window (a window based on count, with a time limit for inactivity).
* **Cold start:** Requires a sufficient amount of verified data before the keyboard model is allowed to trigger `User Anomaly`.
* **Strict privacy requirements (Privacy by Design):**
  * **No storage of historical training data on disk:** Batch training with a local history buffer has been rejected because of the risk of exposing sensitive/biometric information.
  * Prefers **incremental/streaming updates in RAM** with a forgetting factor (candidates mentioned: *Half-Space Trees*, *incremental GMM*, *EWMA*), where raw data/windows are deleted immediately.
  * Never store the characters that are typed; pause the collection in password fields.
  * The finished model file itself should be protected with hardware-bound encryption (TPM / Keychain / DPAPI).

## 6. Open Points for Further Work
* Final choice of feature set (a balance between precision, small windows and privacy) and type of incremental model.
* Concrete mathematical formulation of the trust score, the decay over time, and the resolution of conflicts between the four states.
* Handling of transitions (hysteresis) between the levels of the fallback ladder, and of changes of hardware (e.g. external vs. internal keyboard).
