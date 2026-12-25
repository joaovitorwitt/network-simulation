# After version 1: validation, reach and money

Version 1 exists (release 0.1.0 is a pre-release; 1.0.0 waits for the checks in #117). This
document is the plan for the question that code cannot answer: **will anyone use it, and
for what?** It is a plan, not a promise: each stage ends in a decision, and "stop or change
direction" is a valid outcome.

Nothing here changes the architecture. The product stays what `overview.md` says: a tool to
design networks and learn how they work, where protocol realism is the main differentiator.

## What we believe, and have not tested

| # | Belief | How we would know it is wrong |
|---|---|---|
| B1 | Students of a networking course struggle to *see* what a ping, ARP or a router really does, and existing tools hide the bytes. | In interviews, nobody names this as a problem, or they say Packet Tracer/Wireshark already solve it. |
| B2 | A design tool that runs a deterministic simulation and shows every frame, byte by byte, is worth installing for that. | People open it once and do not come back; they do not finish the "forgotten gateway" scenario. |
| B3 | Instructors would assign it (or a lab built on it) if it is free and works on student machines. | Instructors say their course is tied to Packet Tracer (Cisco Networking Academy) or a lab environment. |
| B4 | The zip download is simple enough (ADR 0015). | A first-time user is blocked by Windows, or cannot find the program. (#115 and #116 test this.) |

Who we think the user is, in order of how sure we are:

1. **A student in a networking course** (Kurose and Ross or similar): the project owner is
   one, so this is the one we can talk to today.
2. **A self-learner** preparing for something like CCNA or just curious.
3. **An instructor** who wants a demo tool or a lab. They are fewer, but they bring many
   students, so they matter most for reach and for any income.

What it competes with: Cisco Packet Tracer (free, tied to Cisco's academy, device-centric),
GNS3 and similar (real router images, heavy setup), Wireshark (real captures, no design),
Mininet (scripts, Linux). Our gap: *design + deterministic run + every layer inspectable*,
in one small download.

## Stage 1: talk to people (about 2 weeks)

Goal: find out whether B1 and B3 hold, before building anything more.

- Interview **5 to 8** people: classmates who took or take the networking course, the
  course's instructor, and one or two people from a community (a networking subreddit, a
  Discord, a course forum). 20 minutes each, in person or on a call.
- Ask about their last experience, not about our idea: "Tell me about the last time you
  tried to understand how a packet gets from A to B. What did you use? What was annoying?"
  Show the tool only at the end.
- **Pass** if at least 3 people describe the problem unprompted, and at least 2 say they
  would use the tool for an assignment, a lab or revision. **Fail** if nobody does: then
  go to Stage 4 with "stop or pivot" as the outcome.

## Stage 2: watch people use it (about 2 weeks, overlaps Stage 1)

Goal: test B2 and B4. This is #116, extended.

- Give 5 people **only the release archive**, with no explanation, and watch (or have them
  record the screen): do they open it, find File > Examples, and get a ping to work?
- Measure: minutes to the first successful ping; where they stopped; what they said aloud.
- **Pass** if 4 of 5 get a ping working in under 10 minutes without help, and at least 2
  want to keep it. Every place someone got stuck becomes an issue, fixed before Stage 3.

## Stage 3: put it in front of an audience (4 weeks)

Goal: see if strangers download and keep using it. Reach is limited by what we can show
quickly, so the first job is a **60 to 90 second demo**: the forgotten-gateway scenario,
from "the ping fails" to "here is the frame, here is why".

Channels, cheapest first (each is a single post, not a campaign):

- The course itself: offer the instructor a ready-made lab (a handout with the three
  scenarios: forgotten gateway, routing loop, switching loop).
- A "Show HN" post and posts in networking and learn-programming communities, with the demo
  and the download link.
- A short write-up in the style "why does this ping fail? A router, byte by byte", which also
  helps search traffic. Written for students, not for experts.
- LinkedIn and the owner's own network.

What we measure **without telemetry** (the program never phones home, and should not):

- Release download counts per archive (GitHub API), stars, issues and discussions opened.
- A feedback link in the Help menu (a short form, and GitHub Discussions).
- Replies to the posts and the interviews.

**Pass** if, in 4 weeks, about 200 downloads of the archives, at least 10 people give
feedback, and at least 3 say they use it more than once. These numbers are guesses; the
point is to write them down *before* we look, so that we cannot talk ourselves into them.

## Stage 4: decide

A short written decision (an ADR), with the numbers from Stages 1 to 3, choosing one:

- **Keep going:** the web version (#108 to #110, ADR 0013) is next, because it is the best
  way to reach people who will not install anything, and a link is how a lab is shared.
- **Change direction:** the audience is different from what we assumed (for example
  instructors only), or the value is in one scenario type; adjust scope.
- **Stop at 1.0:** keep it as a finished portfolio and learning project. That is a fine
  outcome and not a failure.

## Naming, license and trust (decide before Stage 3)

- **Name.** `network-simulation` is a repository name, not a product name: it cannot be
  searched for or remembered. Choose a name, check it is free (domain, GitHub, a quick trademark
  look), and do not use "Packet Tracer", "Cisco" or "Wireshark" in the name or as if we
  were them.
- **License.** The code is "all rights reserved" for now (a deliberate choice while there
  was no audience). Posting it for strangers to use means deciding what they may do:
  keep it closed but free to use, **source-available**, or **open source**. Open source
  helps trust and contributions; it also makes charging for the program itself hard.
  This is the owner's decision and gets an ADR.
- **Trust.** The Windows build is unsigned, so new users see a warning. A code-signing
  certificate costs money every year and Windows still builds reputation slowly. Not worth it
  until there is an audience; then it is the first thing to buy.
- **Content.** Examples and labs follow the *ideas* of the book. We do not copy its text,
  figures or exercises.

## Money: what is realistic

Honest view: a free learning tool with no audience earns nothing yet, and charging
students early would kill the audience we need. So the order is **audience, then trust,
then money**, and money options are listed here only so that today's choices (especially
the license) do not close them.

| Option | Who pays | Fits when | Risk |
|---|---|---|---|
| Free for students, **paid for instructors or schools** (site license, lab packs, classroom features such as assigning a scenario and checking it) | Institutions | Instructors adopt it (B3) | Selling to schools is slow; needs features we do not have |
| **Paid scenario or lab packs** (guided exercises matching a syllabus), the program free | Instructors, self-learners | There is a recurring need for content | Content is work; easy to copy if open |
| **Hosted web classroom** (accounts, class links, progress) | Schools or instructors | The web version exists and is used | Running a service: privacy rules for students, support, cost |
| **Donations / GitHub Sponsors** | Fans | Any audience, even small | Small amounts; good for goodwill, not a plan |
| **Courses, videos, writing** around the tool | Learners | The owner enjoys teaching | Competes for the owner's study time |

Recommendation: do not build any payment feature before the Stage 4 decision. Turn on
GitHub Sponsors only if people ask. If Stage 3 passes, the first experiment is **one
lab pack for one instructor**, free, to learn what a paid one would need.

## What this changes in the work queue

Issues for this plan are in the milestone "M6: Validation". The owner's tasks need the
owner (interviews, recording the demo, posting, choosing name and license); the rest is
work for the codebase and docs (a feedback link, download statistics, lab handouts, the
README with the demo).
