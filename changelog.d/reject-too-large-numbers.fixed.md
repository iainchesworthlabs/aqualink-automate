**The app refuses a number that is too large in a schedule or a setting.** Before, the API accepted some of
these numbers and used a different value. For example, a history retention of 4,294,967,297 days became one
day, and the app then deleted the older detailed history.
