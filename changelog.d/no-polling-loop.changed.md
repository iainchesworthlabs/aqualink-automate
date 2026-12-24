**The app uses less processor time when it waits.** The polling loop is gone: the app sleeps until serial data, a timer, or network activity needs work, and handles serial data when it arrives.
