#pragma once
/// Test build only: an update that fails on purpose. The order is a word in /trial.txt on the card.
namespace trial_test {
void early();              // right after update_trial::begin()
bool cardFails();          // instead of Storage.begin()'s answer
void afterMount();         // notes the start on the card; carries out an order
void beforeFirstScreen();  // just before setup() chooses the first screen
}  // namespace trial_test
