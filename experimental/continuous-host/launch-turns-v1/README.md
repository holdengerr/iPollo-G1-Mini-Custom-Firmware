# Direct worker launch observations

Experimental matched worker and scorer extension. Insert launch.inc in write_epochs after the epochs header before the result loop. Keep it inside the sealed lifecycle receipt. Each LAUNCH row carries job, STARTED confirmation, clean cutoff, launch event seen flag and MCU turn. No MCU or live transport changes.

Call turns(m, life, i, issued) with i immediately after epochs 1 in the authenticated receipt, before the existing scorer removes rescue epochs. The module m supplies the existing numeric fields and need validators. After validation skip exactly issued launch rows and retain all previous checks. The previous scorer rejects the extended format.

A job's extraction on its own launch turn follows the launch event. Extraction on the following job's launch turn under the outgoing job precedes that launch. A positive first_complete_minus_next_launch means the first full result frame was handed to the transmit FIFO in a later turn. The value does not time the first byte or delivery. Missing launch observations remain unknown. These events date collection, never ASIC completion or proof origin. No inference of elapsed time from turns. No live deployment.
